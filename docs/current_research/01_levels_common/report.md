# 01 — Общая техническая часть уровней и трасс MVP: формат, mtool, переиспользуемые объекты, мультиагентная разработка

**Роль:** Deep Researcher
**Дата:** 2026-12-16
**Статус:** review
**Якоря:** `docs/PRODUCT_DECISIONS.md` (B8, уровни MVP, визуальный стиль), решения Product Owner 2026-12-16 (L-058),
`docs/STATUS.md` («Уровни Stage 3 — план ресерча и реализации», T-038…T-042, D-24/D-28/D-29/D-30/D-31/D-32),
`docs/ORCHESTRATOR_LOG.md` (L-056, L-057, L-058), `research/CONSTRAINTS.md` (C1–C10, R1–R15, §3),
`research/05_graphics_levels/*`, `research/09_ai_tooling/*`, `docs/handoff/render_retro.md`,
`docs/perf/render_retro.md`, `include/mt_api/render_retro.h`, `tools/mtlvl_build.py`,
`tools/mtlvl_schema.py`, `tools/mtool.py`, `tools/mtbake/`, `src/render/rr_level*.c`, `src/render/rr_core.c`.
**Рабочая папка:** `docs/current_research/01_levels_common/`

Краткий вывод: текущий пайплайн доводит `level.json` до `.mtlvl` и CPU/GL-рендера только для **уровня без
ассетов и лайтмапов**: `tools/mtlvl_build.py` 1.2.0 (`validate`/`compile`/`info`/`check-source`) работает,
`mtool.py` 1.0.0 умеет только `preview`, а генераторов `gen-mesh`/`gen-texture`/`gen-level`, сборщика `.mtbs`,
`bake-lightmaps`/`bake-level`, `mtlvl_build --lightmap-dir`, привязки `MATL.diffuse_tex` и каталога props **нет**.
Предлагается (на решение оркестратора/PO): аддитивная схема уровня `1.1` (JSON без смены языка: опциональный
слой `track`, ссылки `prefab://` на каталог props с `.mtmesh`/`.mttex` + JSON-манифестом, `world.out_of_bounds`),
в MVP элементы трассы — обычные `props[]` (визуальные ворота — пропы, не `gates[]`), `.mtlvl` v1 в MVP не менять,
`race`/`checkpoints`/таймер не использовать; бюджет трактовать как ≤150k tris на уровень (цель 50–100k),
≤250 draw calls по фактическим `rr_stats` (важно: сейчас каждый `SURF`/`PROP` = отдельный draw call, а
`V-25` считает материалы, а не инстансы), VRAM текстур ≤64 МБ; запросы на доработку инструментов — в §4.2 и §10.

---

## 1. Вопросы и рамка исследования

- **Тема:** `01_levels_common` — общая техническая часть уровней и трасс MVP (`race_ring`, `bando`).
- **Вопросы:**
  1. Техническая реализация уровней/трасс в текущем пайплайне (`level.json → validate → mtlvl_build compile →
     .mtlvl → rr_level_load/rr_upload_level → rr_render_frame/rr_ref`), место слоя `track`, необходимые
     поля/проверки, обратная совместимость `.mtlvl` и фикстур, инварианты мира/СИ/`MT_TICK_HZ=8000`.
  2. Достаточность `mtool`: инвентаризация (что есть/чего нет), обоснование пробелов, список запросов
     оркестратору; код не менять.
  3. Один язык для уровня и трассы: `level.json` + опциональный слой `track` (маршрут, элементы через props,
     флаги/ворота), совместимый с текущим форматом, с планом компиляции без механики в MVP.
  4. Переиспользуемые объекты: формат каталога props (пути, версионирование, `id`, `type`, габариты, коллизия,
     якорь/ориентация, материал, теги) + `.mtmesh`/`.mttex` + JSON-манифест; ссылки из `level.json`/`track`;
     встраивание в mtool/bake/валидатор; совместимость с генераторами и `.mtlvl`.
  5. Мультиагентная разработка уровней/трасс: практики gamedev/level-design/процедурной генерации для нашего
     стека (C17, Python-mtool, LLM-агенты), меры против багов, практические рекомендации в T-038…T-042.
  6. Общие конвенции контента уровней для агентов 02/03: единицы/оси/масштаб, naming, бюджеты, состав
     ассетов, безопасность полёта/спавн/границы, детерминизм и что коммитить, пакет <100 МиБ, web/Stage 5.
  7. План проверки/внедрения (уточнение T-038…T-042), риски, открытые вопросы PO; список расхождений с
     `research/05`, `research/09`, `example_level.json`.
- **Входит в рамки:** общие технические и форматные решения, инвентаризация инструментов, проекты схем/форматов,
  план и конвенции. Конкретная геометрия/наполнение `race_ring` и `bando` — зона исследований 02/03.
- **Не входит:** изменение кода/`tools/`/`src/`/`research/`/`docs/*`; генерация PNG-ассетов (заявка
  оркестратору → агенты-разработчики, см. `texture_request_template.json`); продуктовые/архитектурные решения;
  реализация механики трассы/таймера после MVP; Stage 4/5 интеграция.
- **Метод:** чтение кода/доков/архива `research/`, read-only прогоны `mtlvl_build.py` (валидация/сборка текущей
  фикстуры и временных минимальных уровней в `%TEMP%\gigatool\leveltest`), поиск по коду для проверки реальных
  ограничений (валидатор, компилятор, загрузчик, рантайм), внешние источники (Level Design Book, arXiv-обзор)
  с датой обращения 2026-12-16. Каждое утверждение о текущем состоянии имеет ссылку на файл/строку или вывод
  команды; оценки помечены явно.

---

## 2. Выводы

| # | Вывод | Значение/факт | Источник |
|---|---|---|---|
| 1 | Рабочий путь сборки/загрузки | `python tools/mtlvl_build.py validate|compile|info|check-source` (1.2.0); `.mtlvl` v1; `rr_level_load`/`rr_upload_level`/`rr_render_frame`/`rr_ref`; фикстура 15816 Б, 17 секций, `content_hash=0x7a2a3b5f73850db7`, `source_hash=0xe60c85054bfe1557` | `tools/mtlvl_build.py`, `docs/handoff/render_retro.md` §T-025/T-030, прогон в `verification.md` |
| 2 | `mtool` сейчас — только `preview` | `tools/mtool.py` 1.0.0 (`preview` map/top/ref); остальные команды research/09 (`validate`, `gen-*`, `bake-*`, `registry`, `diff`) отсутствуют; `validate` живёт в `mtlvl_build.py` | `tools/mtool.py:56,1833-1863`; вывод `--help` |
| 3 | Свободный полёт без ворот уже валиден/компилируется | Минимальный `mode="freestyle"` + `race:{}` + `spawn_points` + `col_ground` → 0 ошибок, `.mtlvl` 1624 Б | временный тест в `verification.md` §3 |
| 4 | `track` и `prefab` требуют расширения схемы | Текущая схема 1.0: корень `additionalProperties:false` и обязательный `race`; `track` → V-01 error; `material_ref` не содержит `diffuse`; `resource_ref` уже разрешает `prefab://`, но поле не используется | `research/05_graphics_levels/level_schema.json:8,82-85,304-317`; прогон V-01 |
| 5 | `gates[]` в free-flight тянет race-семантику | `gate.checkpoint` обязателен и проверяется V-03; `mode="race"` требует ≥2 gates/checkpoints (V-22, V-10, V-20…); визуальные ворота MVP лучше делать `props[]` из каталога, не `gates[]` | `level_schema.json:415-477,604-638`; `mtlvl_schema.py:741-780,1366-1384`; тест V-03 |
| 6 | Компилятор не связывает материалы с текстурами | `MATL.diffuse_tex/detail_tex` всегда `0xFFFFFFFF`; `SURF.first_index/index_count` всегда 0; `_collect_tex_refs` собирает лишь `tex://*.mttex` из любого места JSON; тестовая фикстура патчит байты вручную | `tools/mtlvl_build.py:1378-1379,1565-1566,957-972`; `tests/fixtures/rr_ref/make_synthetic.py:7-9,212-217` |
| 7 | Компилятор экспортирует только LOD0 | В `MESD` попадает только LOD0 `.mtmesh`; LOD-цепочка `MESI.lod_next` — только для отдельных `.mtmesh` в `static_geometry.lod.meshes`; для пропов LOD-цепочка не экспортируется | `tools/mtlvl_build.py:1393-1450`; `docs/handoff/render_retro.md` §T-030 (947-951) |
| 8 | Статические пропы в рантайме не мержатся | Каждый видимый `SURF` и каждый `PROP` дают отдельный `draw_elements`/`draw_arrays`; `batches` уменьшают смену состояния, но не число draw calls; `V-25` оценивает материалы/пропы без учёта числа инстансов | `src/render/rr_core.c:3165-3239,3291-3297,3518-3636`; `tools/mtlvl_schema.py:1576-1606` |
| 9 | `GATE`/`CKPT`/`TRIG` не рисуются | Рантайм обходит `SURF` и `PROP`; геометрии ворот из `GATE` в кадре нет; визуал ворот MVP обязан быть `props[]`/`static_geometry` | `src/render/rr_core.c` (frame build), `docs/handoff/render_retro.md` §T-026 |
| 10 | Лайтмапы пока синтетические | `--synthetic-lightmaps` делает по одной 256×256 RGB565 странице на bake-поверхность; `mtbake` есть (`.mtbs` v1, RGB565, bounce/hero), но **нет** продуктивного сборщика `.mtbs` из `level.json` и `mtlvl_build --lightmap-dir` | `tools/mtlvl_build.py:1483-1517`; `tools/mtbake/mtbake.c`; `tests/tooling/test_mtbake.py` |
| 11 | Web-форматы текстур — пробел | `.mttex`/компилятор принимают только форматы 0/1/2/7 (RGBA8/RGB565/DXT1/R8); ETC1/ETC1+alpha/ASTC/DXT5/RGBA4444 в `.mttex` отклоняются, хотя WebGL1 не гарантирует S3TC | `tools/mtlvl_build.py:1094`; `research/CONSTRAINTS.md` §2; `docs/handoff/render_retro.md` §T-026 |
| 12 | Бюджет draw calls критичен для контента | ≤250 draw calls при «1 элемент = 1 draw call» означает ≤~150–200 видимых `PROP`+`SURF` с запасом; нужно либо считать по факту (`rr_stats`), либо ограничить число объектов/реализовать merge статики | `src/render/rr_core.c:3622-3634`; `docs/perf/render_retro.md` §15.4 |
| 13 | Предложение по единому языку | Схема 1.1 (аддитивно): `track` (маршрут + ссылки на props/элементы, без механики), `prefab://` в `props[]`/`static_geometry[]`/`track.elements[]`, `world.out_of_bounds`, `material_ref.diffuse/detail`; `.mtlvl` v1 в MVP без изменений; артефакты — в этой папке | `level_schema_1_1.delta.proposed.json`, `props_catalog.schema.proposed.json` |
| 14 | Каталог props | `assets/props/<namespace>/<category>/<id>/` с `prop.json` (`mt_prop-1.0`), `.mtmesh`, `.mttex`, `gen/*.gen.json` + индекс `catalog.json` (`mt_props_catalog-1.0`); якорь/ориентация `-Z forward/+Y up`, коллайдер, материал с `diffuse`, теги, версия semver, хеши без времени | `props_catalog.schema.proposed.json`, examples |
| 15 | Текущие замеры не доказывают 60 FPS на реальных сценах | `--bench` на synthetic: 0.236–0.242 мс/кадр 1280×720 (RX 550), 3 draw calls / 26 tris; реальные уровни и пост/OSD/UI — Stage 4/T-042; 60 FPS/VRAM/DC на `race_ring`/`bando` — PENDING | `docs/perf/render_retro.md` §15.3–15.4, §16 |

---

## 3. Альтернативы и сравнение

### 3.1 Слой трассы

| Вариант | Совместимость с 1.0/`.mtlvl` v1 | Риск | Механика в MVP | Вердикт |
|---|---|---|---|---|
| **A. `track` в схеме 1.1, метаданные/маршрут, без новых секций `.mtlvl`** (рекомендуется) | Старые файлы 1.0 валидны; `.mtlvl` v1 байт-в-байт для файлов без `track`; компилятор игнорирует `track` (или валидирует ссылки) | Низкий: нет изменений бинаря/рантайма | Нет; визуал — `props[]`, маршрут — описательный | **Принять для MVP** |
| B. `track.elements[]` сразу компилируется в `PROP` | Требует резолва/нумерации id с `props[]`, пересборки при правках | Средний: правки компилятора/валидатора, дублирование источников | Нет | Резерв на пост-MVP |
| C. Отдельный `track.json` рядом с `level.json` | Нужен merge-скрипт и версионирование пары | Средний: рассинхрон файлов | Нет | Пост-MVP как внешняя надстройка к тому же формату `track` |
| D. Новая секция `.mtlvl` `TRCK` + версия 2 сейчас | Ломает/требует версии загрузчика; канон §8: новая секция → version+1 | Высокий для Stage 3 | Нет | Отложить; спроектировать поля в §6.4 |

### 3.2 Ссылка на переиспользуемый объект

| Вариант | Изменение схемы 1.0 | Плюсы | Минусы | Вердикт |
|---|---|---|---|---|
| **`prefab://` (схема уже в `resource_ref`) + поле `prefab` в 1.1** (рекомендуется) | Аддитивное поле в 1.1; regex не меняется | Не вводит новый URL-схему; V-33 уже проверяет | Нужно определить термин «prefab» в доках | **Принять** |
| Новая схема `prop://` | Нужно менять regex `resource_ref` и V-33, тесты | Семантически точнее | Лишняя правка контракта | Только если PO хочет переименовать |
| Без каталога: копировать `mesh`+`material` в каждый `props[]` | 0 | Работает сейчас | Дублирование, ручной труд, ошибки, рост JSON | Не рекомендуется для переиспользуемых объектов (можно для уникальных) |

### 3.3 Версия схемы

| Вариант | Валидатор сейчас | Обратная совместимость | Риск | Вердикт |
|---|---|---|---|---|
| **Новая схема 1.1 вне `research/` (напр. `levels/_schema/level_schema.json` или `tools/level_schema.json`), `format_version` enum `["1.0","1.1"]`; старый `1.0` остаётся валидным** | `default_schema_path()` читает архив `research/05`; нужно `--schema` или обновить default в T-038/39 | Фикстура 1.0 компилируется байт-в-байт (golden проверить) | Низкий | **Принять** |
| Править `research/05/.../level_schema.json` на месте | — | Нельзя: `research/` — read-only архив (`AGENTS.md` п.4) | Нарушение процесса | Запрещено |
| Не менять схему: держать `track`/`prefab` во внешнем манифесте | 0 | 0 | Не «один язык»; `track` не выразить | Не соответствует решению PO |

### 3.4 CLI `mtool`

| Вариант | Соответствие PO «`mtool validate`» | Трудозатраты | Риск | Вердикт |
|---|---|---|---|---|
| **Тонкая обёртка в `mtool.py`: `validate`, `compile`, `info`, `check-source` делегируют в `mtlvl_build.py`; `preview` уже есть; позже `gen-texture`/`gen-mesh`/`bake-*`** | Да | Мало (T-038/39) | Низкий; код валидатора не дублируется | Рекомендуется |
| Оставить `mtlvl_build.py validate` и поправить формулировку приёмки | Частично | 0 | Двусмысленность приёмки | Допустимо решением оркестратора |
| Полный перенос 9 подкоманд research/09 в `mtool.py` сразу | Да | Высоко, дублирование с `mtlvl_build.py` | Регрессии | Нет |

### 3.5 Форматы/размеры текстур (обоснование VRAM)

Расчёт по таблице `research/09_ai_tooling/procedural_textures.md` §7 (байты с полной мип-цепочкой):
256² DXT1 = 43 704 Б; 512² DXT1 = 174 776 Б; 512² RGB565 = 699 050 Б; 512² RGBA8 = 1 398 100 Б;
512² R8 = 349 525 Б; страница лайтмапа 512² RGB565 = 524 288 Б (0.5 МиБ).

| Набор на уровень | Текстур | Объём текстур | Страниц LM (512² RGB565) | Комментарий |
|---|---:|---:|---:|---|
| **Рекомендуемый MVP:** 12–20 уникальных 256²/512² DXT1 + 2–4 R8 detail + 4–8 страниц LM | 16–24 | 0.7–3.5 МБ | 2–4 МБ | С большим запасом до 64 МБ текстур; 70–90% материала — переиспользуемые текстуры каталога |
| Расширенный: 30–40 текстур 512² DXT1 + 8 страниц LM | 30–40 | 5.2–7.0 МБ | 4 МБ | Всё ещё ≪64 МБ; рост — только время генерации/загрузки |
| Все текстуры 512² RGB565 (без DXT1) | 20 | 13.7 МБ | 4 МБ | Влезает в VRAM, но хуже по bandwidth/памяти; DXT1 предпочтительнее на desktop |
| Web-дубль ETC1/RGBA4444 (Stage 5) | 20 | ~3.5–13.7 МБ | — | Требует поддержки форматов в генераторе/компиляторе (сейчас нет) |

Вывод: VRAM ≤64 МБ текстур для MVP **не является узким местом**; узкие места — время pure-Python
генерации (stdlib), число draw calls и реальный fill-rate/постобработка. Рекомендация: генерировать
исходники PNG 256²/512², в `.mttex` — DXT1 (или RGB565 для UI/декалей/прозрачных мест, R8 для detail),
мипы обязательны; параметры текстурирования — low-poly/ретро: ограниченная палитра, Bayer 4×4, 1 тайл =
1–2 м для крупных поверхностей, атлас для пропов.

---

## 4. Анализ/архитектура/механизмы

### 4.1 Текущий пайплайн и инварианты (проверено)

Фактический путь сегодня:

```text
level.json (research/05 schema 1.0, read-only default)
  → python tools/mtlvl_build.py validate <level.json> [--json] [--report PATH] [--schema PATH]
  → python tools/mtlvl_build.py compile <level.json> -o <out.mtlvl>
        [--asset-dir DIR] [--synthetic-lightmaps] [--release] [--strip-editor] [--no-detail-props] [--force]
  → <out.mtlvl> v1 (заголовок 128 Б, таблица секций, секции, 3 хеша)
  → C: rr_level_load() (CPU-валидация/копия образа) → rr_level_info_get() → rr_upload_level() (GL, mock/real)
  → rr_render_frame() (GL) или rr_ref_render()/mt_ref_render (CPU)
  → mt_gl_smoke --level ... --out ... [--bench N]  /  python tools/mtool.py preview <level.json|.mtlvl>
```

Что проверено по коду и прогонам:

- **Инварианты мира/единиц/времени** (`research/CONSTRAINTS.md` §3, `include/mt_api/render_retro.h` I1):
  метры/секунды/радианы, правая тройка, Y-up, −Z forward; кватернионы `[x,y,z,w]`; углы `_deg`; FRD;
  `MT_TICK_HZ=8000` — контент уровней стаетичен и на тик не влияет; рендер читает снапшоты и не пишет
  симуляцию. `RR_LEVEL_VERSION=1`, `RR_DRONE_ENVELOPE_R=0.16f` (`render_retro.h:38-41`).
- **Валидатор** (`tools/mtlvl_schema.py`): подмножество JSON Schema Draft 2020-12 (V-01) + семантика
  V-02/V-03/V-04/G1–G9/V-10/V-11/V-12/V-20/V-21/V-22/V-25/V-26/V-30/V-31/V-33–V-41; часть проверок —
  warning-пропуски без ассетов. Текущая фикстура: 0 ошибок, **21 warning** (включая V-20 на фикстуре
  `CP2→CP3 × col_warehouse_02`, V-32, бюджетные пропуски). `BUDGET_CODES` = V-23…V-30, V-41 (exit 2).
- **Компилятор** (`tools/mtlvl_build.py` 1.2.0, `TOOL_VERSION` строка 36): компилирует 17 секций для
  grid-фикстуры (15816 Б, flags 0xF): INFO/STRT/MATL/MESI/SURF/GRID/PROP/OCTR/GATE/CKPT/SPWN/TRIG/COLL/CBVH/
  AUDI/NAVG (+PVSD); с `--asset-dir` добавляет MESD/TEXI/TEXD; `--synthetic-lightmaps` добавляет LMPI/LMPD.
- **Ограничения компилятора:** `MATL.diffuse_tex/detail_tex` = `0xFFFFFFFF` всегда
  (`mtlvl_build.py:1378-1379`); `SURF.first_index/index_count` = 0 всегда (1565-1566; загрузчик
  трактует `index_count==0` как «весь меш», `docs/handoff/render_retro.md:763-764`); в `MESD` — только LOD0;
  `--synthetic-lightmaps` делает по странице 256×256 на каждую bake-поверхность (1487-1517), `BUDGET_LIGHTMAPS=16`
  при V-26 «max_pages ≤ 8 → error» (валидатор) — расхождение; `.mttex` принимает форматы `0,1,2,7`
  (`mtlvl_build.py:1094`).
- **Загрузчик/рантайм:** `rr_level_load` валидирует заголовок/таблицу/хеши/секции/бюджеты без GL;
  `rr_upload_level` загружает TEXI/TEXD, MESI/MESD, LMPI/LMPD в GL (mock/real), бюджеты 64 МБ текстур/24 МБ
  геометрии/2048 текстур/4096 мешей/16 лайтмапов/≤60000 вершин (`docs/handoff/render_retro.md` §T-028);
  `rr_render_frame` рисует **только `SURF` и `PROP`** (+ sky/placeholder-проходы), каждый элемент = отдельный
  draw call (`rr_core.c:3165-3239,3518-3636`); `GATE`/`CKPT`/`TRIG` геометрии не рисуют; `tint/uv_scale/
  uv_offset/emissive` и `lightmap_rect` в GL-пути пока не применяются (D-30/D-32), `rr_ref` применяет
  `tint/uv/emissive`, только mip0.
- **Обратная совместимость `.mtlvl`:** v1 читается; неизвестные теги игнорируются (тест `ZZZZ` в
  `mtlvl_unit`), неизвестная версия → отказ (`rr_level_load`). Новые секции по канону требуют version+1
  (`research/05_graphics_levels/binary_format_mtlvl.md` §8) → для MVP `.mtlvl` не меняем.

### 4.2 Достаточность `mtool`: инвентаризация и пробелы

| Возможность | Текущее состояние (проверено) | Нужно для полного пайплайна MVP | Пробел/запрос |
|---|---|---|---|
| `mtool validate` | Нет; есть `tools/mtlvl_build.py validate` (1.2.0): V-01 + семантика, `--json/--report/--schema`, exit 0/1/2 | Единая точка входа и 0 ошибок; опционально `--strict`, `--full`, `--binary`, `--asset-dir` | CLI-обёртка `mtool validate` (или переформулировка приёмки); расширить validate ассетами/строгами — T-038/39 |
| `mtlvl_build compile` | Есть: `--asset-dir`, `--synthetic-lightmaps`, `--release`, `--strip-editor`, `--no-detail-props`; ассеты MESD/TEXI/TEXD/LMPI/LMPD | Связка `MATL.diffuse_tex`/`detail_tex`, реальные лайтмапы `--lightmap-dir`, SURF ranges, LOD (при необходимости) | T-039: `--lightmap-dir`; `mat://`/material resolve; тесты |
| `mtlvl_build info` / `check-source` | Есть | Гейт «исходник ↔ бинарь» | Готово (использовать в T-040/41) |
| `mtool preview` | Есть: `map`/`top`/`ref` (через `mt_ref_render`), `--camera`, `--report`; только stdlib | Просмотр карты/разреза/ref для итераций; оверлей `track`/props | Готово для map/ref; track overlay — опционально T-039 |
| `mtool gen-level` | Нет | Не обязателен: PO говорит элементы трассы в `level.json`; шаблоны — опционально | Отложить/опционально |
| `mtool gen-mesh` | Нет; есть только тестовый `tests/fixtures/rr_ref/make_synthetic.py` (боксы + патч `.mtlvl`) | Процедурные `.mtmesh` v1 (UV0/UV1, вершины, LOD0; по возможности LOD1/2), детерминизм, stdlib без numpy | **T-038** |
| `mtool gen-texture` | Нет | PNG-примеры + `.mttex` v1 (DXT1/RGB565/RGBA8/R8, мипы, seam check, PSNR), stdlib без numpy | **T-038** |
| Каталог props / prefab-резолв | Нет; схема не знает `prefab` в `props`; `prefab://` в regex есть | Каталог `catalog.json` + `prop.json`, резолв в `mtlvl_build`/валидаторе, проверка ссылок/габаритов/бюджетов | **T-038** (формат+резолвер) + T-039 (интеграция) — запрос |
| `mtool bake-lightmaps` / сборщик `.mtbs` | Нет; `mtbake` есть (C11, `.mtbs` v1, `lm_index.json`, `page_NNN.bin`, `bake_report.json`, bounce/hero, однопоточный) | Сборка `.mtbs` из `level.json`+мешей/материалов/чартов; вызов `mtbake`; выход `lightmaps/` | **T-039** |
| `mtool bake-level` | Нет | Оркестратор: validate → ассеты → bake → compile → validate binary → preview/отчёты/детерминизм; минимально можно `validate` + `compile --asset-dir --lightmap-dir` + два прогона | **T-039** (минимальный объём) |
| `registry` / `diff` | Нет | Не обязательны для приёмки Stage 3: достаточно манифест-хешей и golden `content_hash`; `diff` полезен, но пост-MVP | Отложить или минимально в T-038 (не блокирует) |
| `.mtbs` / `.mtmesh` / `.mttex` форматы | `.mtmesh` v1 и `.mttex` v1 читаются компилятором; формат `.mtbs` описан в `mtbake.h` (chart 84 Б vs research 80 Б, D-28) | Совместимые генераторы строго по этим форматам | T-038/39; зафиксировать 84 Б как факт |
| Валидатор с ассетами | Нет `--asset-dir` в `validate`; V-23/24/27/28/29/41, V-05…V-09 trimesh — только warning | Считать трис/байты/страницы по реальным `.mtmesh`/`.mttex`/лайтмапам; проверять prefab/track | T-039 |
| Web-текстуры | Компилятор не принимает ETC1/ASTC/RGBA4444; GL-загрузчик принимает при caps | Формат для WebGL1 (Stage 5) или отдельная сборка `.mtlvl --web` | Отдельный запрос/ресерч Stage 5 |
| OOB/respawn механика | Нет полей/кода; `world.bounds` есть | Невидимые стены/предупреждение/respawn 5–10 с | Stage 4 `mt_app`; поля схемы 1.1 (проект) |

**Запросы оркестратору (не правки исследования):**
- **R-01 (T-038):** CLI-обёртка `mtool validate/compile/info/check-source` поверх `mtlvl_build.py` (или
  официально закрепить `mtlvl_build.py validate` как «mtool validate» в приёмке).
- **R-02 (T-038):** реализовать генераторы `mtool gen-texture` и `mtool gen-mesh` на **stdlib Python**
  (без numpy, см. расхождение §4.8), с детерминизмом, тестами, бюджетами; поддержать форматы `.mtmesh` v1
  и `.mttex` v1 (0/1/2/7), мипы, PSNR/seam; плюс каталог props (индекс+манифест) и prefab-резолвер.
- **R-03 (T-039):** `.mtbs`-сборщик из `level.json` + ассетов, `mtool bake-lightmaps`/`bake-level`
  (минимальный), `mtlvl_build --lightmap-dir`, реальная привязка `MATL.diffuse_tex/detail_tex` (из
  `material_ref.diffuse/detail` или `mat://` манифеста), `SURF` ranges при необходимости, валидатор с
  ассетами/prefab/track, сохранение байт-в-байт фикстуры 1.0.
- **R-04 (T-042/Dev-D, при необходимости):** довести GL-паритет `tint/uv_scale/uv_offset/emissive/lightmap_rect`
  и мип-фильтрацию на реальных уровнях (сейчас не применяются/только mip0), иначе визуальная приёмка
  расходится с `rr_ref`.
- **R-05 (Stage 5, отдельный ресерч/задача):** формат текстур для WebGL1 (ETC1/ASTC/RGBA4444) в
  генераторе→`.mttex`→компиляторе→загрузчике; иначе desktop DXT1 `.mtlvl` не загрузится на WebGL1 без
  S3TC.
- **R-06 (Stage 4):** реализация невидимых стен/предупреждения/таймера respawn 5–10 с по `world.bounds`
  и `world.out_of_bounds` (проект полей ниже).
- **R-06b (решение по бюджету draw calls):** нужен ли merge статических `PROP` в компиляторе/рантайме или
  ограничиваем число видимых объектов в контенте (рекомендация: начать с ограничения, замер T-042).
- **R-07 (заявка на PNG):** примеры 10–20 PNG для 02/03 — заявка оркестратору по шаблону
  `texture_request_template.json`; генераторы пишут агенты-разработчики (stdlib/MIT), хранение — в папках
  исследований 02/03 (или 01 — по решению оркестратора).

### 4.3 Единый язык уровня и трассы (проект)

**Модель.** Уровень — неизменяемая локация (геометрия мира, коллайдеры, окружение, спавны, камера, свет).
Трасса — изменяемое дополнение (маршрут, визуальные/игровые ворота, флаги, препятствия). Один язык: `level.json`
формата `1.1` с опциональным объектом `track` (JSON Schema-фрагмент — `level_schema_1_1.delta.proposed.json`,
пример — `level_with_track.example.json`).

**Ключевые правила MVP:**
1. Оба MVP-уровня (`race_ring`, `bando`) — **свободный полёт**, `meta.mode: "freestyle"`, без `gates[]`,
   `checkpoints[]`, `triggers[].action` гоночных типов и без `race`-механики; `"race": {}` можно оставить для
   совместимости с 1.0 (или опустить в 1.1).
2. Визуальные ворота/флаги/ориентиры — обычные `props[]` (ссылки `prefab://` на каталог), а не `gates[]`:
   это снимает V-03 (gate→checkpoint), G-проверки и race-семантику и соответствует решению PO «обычные пропы
   без механики таймера». В `race_ring` несколько ворот хардкодятся в `level.json` (решение PO).
3. Опциональный `track` — описание маршрута: `id`, `kind` (`loop|slalom|freestyle_route|corridor`),
   `closed`, `route.nodes[]` (`position`, `pass_direction`, `prop` = id визуального пропа, `radius_m`, `tags`).
   В MVP `track` носит справочный характер: валидатор проверяет уникальность id, ссылки `prop`, границы,
   норму `pass_direction`; **механики нет**: нет таймера, очков, рекордов, обязательного порядка прохождения.
4. `track.elements[]` (размещения из каталога) допускаются схемой для будущего вынесения трассы, но в MVP
   рекомендуется держать визуал в `props[]`, чтобы не было двух источников истины; ids уникальны между
   `props[]`, `static_geometry[]` и `track.elements[]` (валидатор).
5. Компиляция в MVP: `track` **не меняет `.mtlvl` v1** (никаких новых секций, фикстура 1.0 байт-в-байт).
   После MVP: новая секция `TRCK` (version 2 или sidecar-декодер) — проект в §6.4; механика (порядок,
   таймер) — отдельный этап после MVP.

**Проверки валидатора для `track` (проект, для T-038/39):** `T-01` id уникальны (уровень+track); `T-02`
`track.route.nodes[].prop` ссылается на существующий `props[]`/`track.elements[]`; `T-03` позиции внутри
`world.bounds`; `T-04` `pass_direction` единичный `|v|∈[0.999,1.001]`, если задан; `T-05` `closed=true` →
≥2 узлов; `T-06` `kind="loop"` с `closed=false` → error/warning; `T-07` узел `kind="gate"` без `prop` →
warning (визуал не найден); `T-08` `respawn_after_s` 5…10; `T-09` неизвестные ключи в `track` → V-01
(кроме `extensions`); `T-10` в MVP предупреждение, если `track` использует будущие поля механики.

### 4.4 Каталог переиспользуемых объектов (props)

**Раскладка (проект):**

```text
assets/props/
  catalog.json                          # mt_props_catalog-1.0: id, uri, path, type, version, tags, manifest_hash
  shared/
    gates/gate_square_2m/
      prop.json                         # mt_prop-1.0
      gate_square_2m.mtmesh             # v1: LOD0..LOD2 в одном файле, file_hash
      gate_frame.mttex                  # v1: форматы 0/1/2/7, мипы
      gen/gate_square_2m.mesh.gen.json  # mt_meshgen-1.0 (исходник)
      gen/gate_frame.tex.gen.json       # mt_texgen-1.0 (исходник)
    obstacles/container_20ft/...
levels/<id>/
  level.json                            # 1.1: props[].prefab, track
  gen/...                               # спеки уникальных мешей/текстур уровня
  <id>.mtlvl                            # скомпилированный бинарь (по решению PO о коммите)
```

**Манифест `prop.json` (`mt_prop-1.0`)** — поля (полная схема — `props_catalog.schema.proposed.json`, пример —
`prop_manifest.gate_square_2m.example.json`):
- `schema`, `format_version`, `id` (`shared/gates/gate_square_2m`), `uri` (`prefab://…`), `version` semver,
  `type` (`gate|flag|obstacle|container|ramp|building|vegetation|marker|decal|kit`), `name`, `description`,
  `license` (`CC0-1.0`/`MIT` только), `tags`;
- `dimensions_m` (`width/height/depth`, `bounds_min/max`), `anchor` (`origin`: center/bottom_center/top_center,
  `offset_m`, `forward_axis: "-Z"`, `up_axis: "+Y"`, `pass_axis: "-Z"` для ворот, `snap_m`, `rotation_step_deg`);
- `mesh`: `uri`, `vertex_format` (`world|prop`), `vertex_count` (≤60 000), `triangles_lod0`, `lods[]`
  (`level`, `triangles`, `index_count`, `target_ratio_q16`, опц. `mesh_uri` для отдельных LOD-мешей),
  `aabb_min/max`;
- `materials[]`: `slot`, `id` (`mat://…`), `variant`, `diffuse` (`tex://…mttex`), `detail`, `tint`, `uv_scale`,
  `uv_offset`, `alpha_ref`, `emissive`, `flags`;
- `collision`: `type` (`none|box|convex|mesh`), `half_extents`, `offset_m`, `vertices`/`mesh_uri`, `surface`,
  `friction`, `restitution`, `flags`; для ворот с проёмом — `none` или боксы рамы вне проёма (иначе G6/V-09);
- `placement`: `default_static`, `default_shadow`, `allow_material_patch`, `allow_collider_override`,
  `animation`; `capabilities`: `pass_through_opening`, `lightmap`, `track_gate`, `track_obstacle`, `destructible`;
- `budget` (tris/texture_bytes/geometry_bytes), `provenance` (`generator`, `tool`, `spec`, `spec_hash`, `seed`),
  `files[]` (`path`, `role`, `content_hash`, `file_hash`, `size_bytes`), `warnings[]`.
- Инварианты: пути относительные POSIX без `..`/`\`; id/uri совпадают; хеши xxHash64 seed 0; сортировка
  записей `catalog.json` по `id`; без timestamp/абсолютных путей; версия объекта меняется при изменении
  геометрии/коллайдера/якоря.

**Ссылка из `level.json`/`track`:** `props[]` (а для крупных lightmap-объектов — `static_geometry[]`) получает
`"prefab": "prefab://shared/gates/gate_square_2m"` вместо `mesh`+`material`; `transform` — на уровне; опционально
`material_patch`, `collider`, `static`, `shadow`, `animation`. `track.elements[]` — та же форма с `role`.
Резолвер (T-038) разворачивает `prefab` в конкретные `mesh`/`material`/`collider` до `validate`/`compile`:
`props[]` остаётся в `PROP`/`MATL`/`MESI`/`MESD`, `static_geometry[]` — в `SURF`/`MESI`/`MESD`; **`.mtlvl` v1
не меняется**. Валидатор с `--props-dir` проверяет существование манифеста, тип, `caps.lightmap` для
`static_geometry`, габариты/AABB, коллайдер в V-09/G6, бюджеты трис/байт по `budget`/`mesh`/`materials`.

**Совместимость с процедурными генераторами и `.mtlvl`:** `gen-mesh` пишет `.mtmesh` v1 (формат из
`research/09_ai_tooling/procedural_meshes.md` §13; текущий компилятор проверяет magic/version/header_size/LOD-
таблицу/индексы/file_hash, `tools/mtlvl_build.py:975-1079`); `gen-texture` пишет `.mttex` v1 (заголовок 48 Б +
мипы + xxHash64; форматы 0/1/2/7 принимаются компилятором, `mtlvl_build.py:1082-1118`); манифест — обычный
JSON, канонизируемый как `level.json`. Для MVP LOD-цепочка пропов не компилируется глубже LOD0 (см. §4.1);
рекомендация: LOD0 пропов держать экономным (ворота ~78 tris, контейнер ~60, пропсы ≤100–300 tris), для
крупной статики использовать `static_geometry.lod.meshes`. При появлении полноценного LOD-экспорта (T-039/пост)
формат `.mtlvl` расширяется аддитивно.

**Escape-план для текстур:** пока `MATL.diffuse_tex` не заполняется компилятором, визуальный текстурный
рендер возможен только через ручной патч `.mtlvl` (как в `make_synthetic.py`) — это **неприемлемо** для
T-040/41. Поэтому привязка `material_ref.diffuse/detail` → `TEXI`-индекс обязательна в T-039 (см. R-03).

### 4.5 Границы, спавн, безопасность полёта (общая конвенция)

- **Playable AABB** = `world.bounds` (`level_schema.json:152-156`). Компилятор/валидатор пропускают геометрию
  внутри `bounds + 8 м` (V-04), ворота — внутри `bounds` (G7). В рантайме сейчас нет автоматической стены
  или respawn по границам: это Stage 4 (`mt_app`). Для MVP-уровней закладываем поля-проект
  `world.out_of_bounds` (аддитивно в 1.1; значения по умолчанию можно не писать):
  `enabled=true`, `hard_wall=true`, `warning_distance_m=3.0`, `warning_message_key="oob.return_to_bounds"`,
  `respawn_after_s=7.0` (диапазон 5…10), `respawn_point` (id из `spawn_points[]`, по умолчанию `kind="respawn"`).
- **Поведение (для Stage 4, зафиксировать в задаче):** невидимые стены по граням `world.bounds`;
  при приближении/выходе за `warning_distance_m` показать локализованное предупреждение «вернуться в границы»
  (RU/EN по `warning_message_key`); если дрон остаётся вне границ/не вернулся `respawn_after_s` секунд —
  respawn на `respawn_point` без штрафа и без остановки симуляции (детерминированно от тика).
  Валидатор 1.1 проверяет диапазон `respawn_after_s` 5…10 и существование `respawn_point` (V-03-подобно).
- **Спавн:** `spawn_points[]` с `kind="freestyle"` (и `respawn`) обязателен; `altitude_agl_m` 0.5…30;
  V-11 проверяет сферу 0.16 м против коллайдеров; стартовая зона — свободный коридор ≥10–15 м перед первым
  визуальным ориентиром, без коллайдеров в радиусе ≥2×envelope; спавн не должен быть направлен в стену/в
  узкий проход (для `freestyle` V-12 не применяется, поэтому это ручная/дополнительная проверка — включить
  в чек-лист 02/03 и, по возможности, в T-039 как advisory warning).
- **Пол:** `col_ground` (box, верх на y=0) или террейн-коллайдер; V-10 проверяет только race-полилинию и
  потому на freestyle не сработает — для MVP добавить проверку «луч вниз из сетки/точек трассы/спавна» как
  advisory или в тест уровня (см. §10, T-040/41). Дыры в полу — критичный класс багов.
- **Безопасность полёта:** минимальный проём ворот ≥0.6×0.6 м (G1), клиренс ≥0.10 м при конверте 0.16 м (G2);
  для комфортного FPV на 5" рекомендуется проём ≥1.5×1.5 м (G8: ≥24 px на 1280/HFOV120 на дистанции решения
  15 м — расчёт в `research/05/report.md` §6.4), коридор `radius_m` по умолчанию ≥0.45…0.8 м; повороты
  маршрута ≤90° (G5) и дистанции между узлами 8…120 м (G4) — полезные ориентиры для `track` даже без механики.
  Опасные/узкие места — освещать цветом/эмиссивом, но не перегружать draw calls.

### 4.6 Мультиагентная разработка уровней/трасс: практики и минимизация багов

Синтез проверенных практик (Level Design Book «Metrics»/«Playtesting», см. §11) и внутреннего опыта проекта
(L-053…L-058, D-21/D-24/D-29/D-31):

1. **Blockout → метрики → арт.** Сначала серые боксы/пропорции и метрики (`envelope 0.16 м`, проёмы, коридоры,
   высоты, дистанции, FOV 120–160°), проверка полёта/видимости, только потом текстуры/лайтмапы/декор. Метрики
   не «магия»: главный критерий — внутренняя согласованность и проверка рендером/симуляцией.
2. **Единый источник истины — схема + валидатор до контента.** Сначала T-038 фиксирует схемы 1.1, каталог
   props, генераторы и тесты; T-039 — свет; только потом T-040/41 пишут контент JSON. Агент контента правит
   только свои JSON/спеки, не трогает `tools/`, `src/`, `include/`, `docs/` и не редактирует бинарники руками.
3. **Ограниченные зоны владения (файлы/ветки):** каждый субагент — своя ветка `task/T-NNN-*`, PR с одной
   задачей; зоны T-038 (`tools/` генераторы + новые модули + `tests/tooling/` + CMake), T-039 (`tools/mtlvl_build.py`,
   `mtlvl_schema.py`, `mtool.py`, сборка `.mtbs`, `tools/mtbake/` при необходимости), T-040 (`levels/race_ring/`,
   `tests/fixtures`/golden), T-041 (`levels/bando/`), T-042 (`src/render/` только при багах, `tools/mt_gl_smoke.c`,
   `tests/tooling/`, `docs/perf`, `docs/handoff`). Пересечение T-038/T-039 по `tools/` — интерфейсный контракт
   (`props_catalog.schema.proposed.json`, `level_schema_1_1.delta.proposed.json`) и последовательный merge
   или явный порядок ревью.
4. **Машиночитаемые циклы правок.** Использовать `mtlvl_build.py validate --json` (коды/пути/`fix_hint`-аналог):
   одна итерация — одно логическое изменение, после каждого — `validate`; `exit 2` = бюджет, `exit 1` = правила;
   не «накопить и потом». Для 1.1 добавить в отчёт `category`, `unit`, `fix_hint` (как в research/09) — полезно,
   но не блокирует MVP.
5. **Детерминизм и golden как регрессионный щит.** Сид только явный; запрет `time/random/os.urandom/getenv`
   в генераторах; канонический JSON; два прогона генерации/сборки → `cmp`/`sha256`; `content_hash`/`source_hash`
   уровня и `file_hash` ассетов фиксируются в PR/тестах; существующая фикстура `example_level.mtlvl` 15816 Б
   должна остаться байт-в-байт (регрессионный тест `mtool_mtlvl`). Хранить golden-хеши, а не тяжёлые PNG.
6. **Бюджеты как тесты, а не пожелания.** Считать реальные числа по собранному `.mtlvl` (`info --json`:
   tri_count, texture_bytes, lightmap_bytes, секции) и по `rr_ref`/`mt_gl_smoke` (`rr_stats`: draw_calls,
   triangles, texture_bytes, buffer_bytes, vram_estimate_kb). Учитывать поправку §4.2/вывод 8/12: draw calls =
   число видимых `SURF`+`PROP`, а не только материалов; вести в PR таблицу «бюджет / факт / запас».
7. **Ревью-гейты и независимая проверка.** Оркестратор принимает PR по DoD: `validate` 0 ошибок (warnings —
   только явно перечисленные), два прогона `compile` побайтово равны, `check-source` OK, `mt_ref_render`/
   `mtool preview` кадры просмотрены (карта + 2–3 ref-ракурса), `mt_gl_smoke --bench` на реальном уровне
   (если GL доступен) или SKIP-протокол, тесты/`ctest`/`check_*` зелёные, `research/`, `docs/*` не тронуты.
   Внешний аудитор (`docs/AUDITOR.md`) — после T-042. Для PR контента приложить diff бюджетов и скриншоты.
8. **Smoke/симуляция полёта.** Сейчас в `mt_sim` нет интеграции уровней. До Stage 4 использовать: `rr_ref`
   с камерами `spawn`, `preview`, 2–3 промежуточными точками маршрута; `rr_level_raycast`/`overlap_sphere`
   (CPU-тест: спавн/коридоры/пол); проверку «трасса достижима прямой видимостью» (LOS между узлами `track`
   на высоте полёта; в T-039 можно добавить advisory-проверку как аналог V-20 для `track`).
9. **Промпт-дисциплина для LLM-агентов контента:** в задании явно перечислять: схему/версию, зону
   владения, бюджеты (числа), инварианты осей/единиц, запрет на внешние ассеты и ручную правку бинарей,
   цикл `generate → validate → preview → fix → build → determinism → commit`, критерии готовности и формат
   отчёта (пути, хеши, бюджет-таблица, список отклонений). Шаблон research/09 `ai_agent_workflow.md` §2
   использовать как основу, **вырезав** race/таймер/`gates[]` и заменив на freestyle/`props[]`/`track`.
10. **Против повторяющихся ошибок:** после 3 неудачных итераций — менять подход (проём/дистанция/плотность/
    масштаб), а не подгонять числа; типовые ошибки — в таблицу «симптом → причина → фикс» (адаптировать
    §6 `ai_agent_workflow.md`: V-01, V-03, V-04, V-11, V-25, G6, V-33, V-35, V-36, V-09, V-37; для freestyle
    без `gates[]` G-проверки не применяются, но проёмы/коридоры проверяются глазами/ref).

### 4.7 Общие конвенции контента для агентов 02/03

| Тема | Конвенция |
|---|---|
| Единицы/оси/масштаб | метры, секунды, радианы; углы `_deg`; Y-up, −Z forward, правая тройка; кватернион `[x,y,z,w]`, `|q|∈[0.999,1.001]`; масштаб >0; конверт дрона 0.16 м; «тайл» текстур 1–2 м; `MT_TICK_HZ=8000` — только симуляция, не контент |
| Идентификаторы | `^[a-z0-9][a-z0-9_.-]{0,63}$`; префиксы: `sg_` статика, `pr_` проп, `col_` коллайдер, `sp_` спавн, `wp_` узел маршрута, `te_` элемент трассы; `id` уникальны в массиве и между `props`/`static_geometry`/`track` |
| Имена файлов/пути | `levels/<id>/level.json`, `levels/<id>/<id>.mtlvl`, `levels/<id>/gen/*.mesh.gen.json|*.tex.gen.json`; `assets/props/<namespace>/<category>/<id>/prop.json`; POSIX `/`, без `..`, `\`, абсолютных путей; `resource_ref` со схемой (`mesh://`, `tex://`, `mat://`, `prefab://`, `snd://`) |
| Форматы | `level.json` 1.1 (JSON, UTF-8, LF); `.mtmesh` v1; `.mttex` v1 (0 RGBA8/1 RGB565/2 DXT1/7 R8 — только они проходят компилятор); `.mtlvl` v1 (версию не менять в MVP); `.mtbs` v1 (chart 84 Б, факт D-28) |
| Состав ассетов уровня | `level.json`; `gen/*.gen.json` для уникального; ссылки `prefab://` на shared-каталог (ворота, контейнеры, рампы, флаги, бочки, деревья…); `props[]` — визуальные элементы; `static_geometry[]` — земля/крупные здания/свет; `colliders[]` — земля + препятствия; `spawn_points[]`; опц. `track`; `.mtlvl`; отчёты/превью (вне коммита или по решению PO) |
| Бюджеты | ≤150k tris на уровень (цель 50–100k; уточнить у PO — §10 Q1), ≤250 draw calls (реально — число видимых SURF+PROP; ориентир ≤150–200 с запасом), VRAM текстур ≤64 МБ, VRAM всего ≤96 МБ (V-41), геометрия ≤24 МБ (V-28), ≤8 страниц LM 512² (V-26; до 16 в компиляторе — не превышать 8 для MVP), меш ≤60 000 вершин (V-29), динамических пропов ≤24 (V-30), `fog.end_m` — жёсткий draw distance |
| Безопасность полёта | спавн вне геометрии, пол сплошной, коридоры свободны, проёмы ≥1.2–2.0 м (минимум 0.6), нет room-escape/дыр, границы `world.bounds` + `out_of_bounds` (warning + respawn 5–10 с, Stage 4), запас ≥15–20% по трис/DC |
| Детерминизм | только явные seed; собственные детерминированные генераторы (stdlib, свои sin/cos/шум/PNG/DXT1, без numpy/libm в байт-влияющих путях, без `time/random`); сортировка ids; канонический JSON; мипы/PNG без `tIME`; два прогона → байт-в-байт; `source_hash`/`content_hash` в отчёте |
| Что коммитить | рекомендовано: `level.json` + `gen/*` + `assets/props/**` (манифесты+спеки) + финальный `.mtlvl` + golden-хеши/тесты; `.mtmesh/.mttex` — по решению (можно пересобирать в CI и сверять `.mtlvl`); тяжёлые PNG-исходники — не в основной пакет, только в папку исследования/по запросу; `.mtlvl` не мержить руками, только пересборкой; бинарники небольшие (2 уровня ~3–10 МБ) |
| Пакет <100 МиБ | C6 (`CONSTRAINTS.md`); два `.mtlvl` по 1.5–5 МБ = 3–10 МБ; текстуры внутри `TEXD` (DXT1), лайтмапы внутри `LMPD`; запас огромный; проверять фактический размер `ls`/`check_size.py` при сборке пакета (Stage 4/6) |
| Web/Stage 5 | `.mtlvl` загружается через `fetch`→`ArrayBuffer` (v0.2 §6); компилятор не парсит JSON в рантайме; ограничения: форматы текстур (DXT1 → нужен ETC1/RGBA4444-путь), память, размер `.mtlvl` ≤5 МБ, `fog.end_m`/объекты умеренно; GLSL ES100 тот же контент; не тащить новые зависимости; web-часть — Stage 5 |
| Лицензии | только собственная процедурная генерация CC0-1.0/MIT; без внешних моделей/текстур/звуков; `meta.license` и `prop.license` обязательны; внешние обзоры/вики — только ссылка+дата, без копирования ассетов |
| Документы/отчёты | `out/<id>/validation_report.json` (текущий формат — массив issues), `bake_report.json`, `preview_*.png`; в PR — хеши, бюджет-таблица, список предупреждений и отклонений |

### 4.8 Расхождения с `research/05`, `research/09` и `example_level.json`

`research/` — архив, не редактируется; новый ресерч для уровней — источник истины (`L-058`). Список:

| # | Источник | Расхождение | Что предлагается для MVP |
|---|---|---|---|
| 1 | `research/05/example_level.json`, `research/09/ai_agent_workflow.md` §7.1 | `mode:"race"`, 6 `gates[]`/`checkpoints[]`/`triggers[]`, `race.laps/time_limit/leaderboard`, 6-вороточный круг 353 м | MVP free-flight: `mode:"freestyle"`, без `gates/checkpoints/race`-механики, визуальные ворота — `props[]`; арена 150–250 м по PO (детали — 02/03) |
| 2 | `research/05/report.md` §7, `perf_budget.md` | «статические пропы мержатся в мир на компиляции» (−70 draw calls) | Сейчас merge не реализован: каждый `PROP`/`SURF` = draw call (`rr_core.c`); V-25 занижает оценку. Либо ограничить объекты, либо запрос на merge (R-06b) |
| 3 | `research/05/report.md` §4.1, `binary_format_mtlvl.md` §4.15 | Ворота — секция `GATE` + рендер геометрии ворот | Рантайм `GATE` не рисует; визуал ворот — `PROP`/`SURF` |
| 4 | `research/05/report.md` §1, `CONSTRAINTS.md` §2 | Форматы desktop DXT1 + web ETC1/ASTC/RGBA4444 | Компилятор принимает только 0/1/2/7; ETC1/ASTC/DXT5/RGBA4444 в `.mttex` отклоняются; web-путь — Stage 5 R-05 |
| 5 | `research/05/report.md` §5.2, `§6.5`, `binary_format_mtlvl.md` §4.7 | Реальный bake `mtbake` 12 с, 512² страницы, `lmpi`/`lmpd`, 8 страниц | В компиляторе только `--synthetic-lightmaps` 256² по странице на bake-поверхность; нет `--lightmap-dir`/сборщика `.mtbs`; `BUDGET_LIGHTMAPS=16` vs V-26≤8; реализовать в T-039, ограничить 8 |
| 6 | `research/05/report.md` §6.5 V-23/V-24 | ≤400k tris уровень / ≤150k в кадре | PO: «≤150k tris (цель 50–100k)» — трактуем как лимит на уровень (и запас), уточнить у PO (Q1); в любом случае ≤150k на уровень автоматически ≤150k в кадре |
| 7 | `research/05/report.md` §6.5 V-25 | Draw calls — оценка по батчам/материалам | Фактически draw calls = число видимых SURF/PROP; V-25 не учитывает инстансы; проверять `rr_stats`/ограничивать объекты |
| 8 | `research/05/report.md` §6.5 V-26 | `max_pages ≤ 8` (error) | Компилятор разрешает до 16 и делает по странице на bake-поверхность; для MVP держать ≤8 страниц, T-039 выровнять |
| 9 | `research/05/level_schema.json:304-317` | `material_ref` не содержит `diffuse`/`detail`; `MATL` всегда 0xFFFFFFFF; `SURF.index_count=0` | 1.1: `material_ref.diffuse/detail` (или `mat://` манифест) → T-039 обязателен; иначе текстуры не попадут в рендер |
| 10 | `research/05/report.md` §6.5 V-31/V-32, `tool_specs.md` | `--full`, V-32 round-trip, `validation_report` с `category/fix_hint` | Сейчас CLI validate без `--full/--strict/--binary`; V-32 всегда warning; отчёт — плоский массив. Для MVP достаточно текущего; расширить в T-039/пост-MVP |
| 11 | `research/05/level_schema.json:8`, `race` | `race` обязателен в корне даже для freestyle (шаблоны пишут `race:{}`) | 1.1: сделать `race` необязательным (или оставить `{}`); старые 1.0 валидны |
| 12 | `research/05/binary_format_mtlvl.md` §8 | Новая секция → version+1; загрузчик отвергает version≠1 | В MVP `track` не компилируется в бинарь; пост-MVP — `TRCK` + version 2/приём version 1,2 |
| 13 | `research/05/report.md` §6.5 V-20/фикстура | Warning V-20 на `example_level.json` сохранён (D-21) | Не менять фикстуру/golden; новые freestyle-уровни без чекпоинтов V-20 не triggering; для `track` при желании advisory-LOS |
| 14 | `research/09/report.md` §1, `tool_specs.md` | 9 подкоманд `mtool` (`validate`, `gen-level`, `gen-mesh`, `gen-texture`, `bake-lightmaps`, `bake-level`, `preview`, `registry`, `diff`), пакет `tools/mtool/`, numpy 2.1 | Реально: `tools/mtool.py` (только `preview`) + `tools/mtlvl_build.py`; numpy запрещён PO/T-038 (stdlib-only) → генераторы переписать на stdlib, оценки времени research/09 недействительны (оценка: 2–5 с/текстура 512² вместо 0.5–1.2 с) |
| 15 | `research/09/tool_specs.md` §3.2, `ai_agent_workflow.md` §7.1 | Шаблон `race_ring` — `mode:"race"`, 6 ворот, `laps/time_limit`, 353 м; `bando_yard` 80×80 | Заменить на free-flight шаблоны/канон 02/03; арена race_ring 150–250 м (PO), bando — промзона/стройка |
| 16 | `research/09/procedural_textures.md` §7, `procedural_meshes.md` §13 | `.mtmesh` с uv1/LOD1-2; `.mttex` форматы включают RGBA8/RGB565/DXT1/R8 | Компилятор поддерживает `.mtmesh` v1 (LOD0 в MESD, LOD-таблица читается), `.mttex` 0/1/2/7; uv1 для лайтмапов через `.mtbs`-сборщик (T-039) |
| 17 | `research/09/lightmap_baker.md` §3, §12 | `.mtbs` chart 80 Б, `mtbake` CLI `--scene ... --out ...`; потоки дают одинаковые байты | Реализация: chart 84 Б (D-28), однопоточная (jobs записывается, не влияет); CLI совпадает; сборщика `.mtbs` нет — T-039 |
| 18 | `research/09/report.md` §6, `tool_specs.md` §3.8–3.9 | `assets/registry.json`, `assets.lock.json`, `mtool diff` обязательны в workflow | Для Stage 3 можно ограничиться манифестами с хешами и golden `content_hash`; registry/diff — пост-MVP (или минимально, если оркестратор решит иначе) |
| 19 | `research/09/ai_agent_workflow.md` §5, §8 | Критерии `warnings ≤3`, `--strict`, `--renderer ref` SSIM | Сейчас warnings на уровне без ассетов неизбежны (21 на фикстуре); критерий MVP — **0 errors**, остальные warnings — явным списком; после T-039 ассетные проверки станут реальными |
| 20 | `research/05/report.md` §6.1, `example_level.json` | `world.bounds` + «out-of-bounds reset trigger» | Нет полей таймера/предупреждения; проект `world.out_of_bounds` (1.1) и Stage 4 задача; в MVP можно не задавать (defaults) |

---

## 5. Математика и алгоритмы (бюджеты и проверки)

### 5.1 Бюджет треугольников и draw calls

- Потолок PO: **≤150 000 tris на уровень**, цель **50 000–100 000**. `V-23` канона — ≤400 000, `V-24` — ≤150 000
  в кадре; трактовка PO строже и автоматически удовлетворяет V-24.
- Типовые размеры (verified, `research/09/procedural_meshes.md` §12): terrain 96×96 = 18 432 tris
  (128×128 = 32 768); склад 12×8×6 ≈ 840; ворота square 78; контейнер 60 (до 96); рампа 22; флаг 48;
  дерево 40; куст 24; цилиндр-стойка 16. Пример раскладки на 60–90k: террейн 18k + здания/каркасы 30–45k +
  ворота/пропсы 10–20k + растительность 5–10k. Оценка, требует проверки по факту `info --json`.
- **Draw calls (важно):** в текущем рантайме каждый видимый `SURF` и каждый `PROP` = 1 `draw_elements`/
  `draw_arrays` (`rr_core.c:3622-3634`); `batches` ↓state changes, но не draw calls. Значит при лимите 250
  целимся в **≤150–200 видимых объектов** (`static_geometry` + `props`) после отсечения `fog.end_m`/frustum,
  с запасом; 200+ видимых объектов → риск превышения. `V-25` в валидаторе считает материалы, а не инстансы,
  поэтому **не использовать V-25 как единственную оценку**; фактические `draw_calls` — из `rr_ref`/`mt_gl_smoke`
  (stats) в T-042. Варианты: (а) ограничить число пропов/статик в контенте; (б) запросить merge статических
  `PROP` в компиляторе/рантайме (отдельная задача, вне MVP-критики, если контент укладывается).

### 5.2 VRAM и лайтмапы

- Формулы: DXT1 байт = `Σ max(1,w/4)·max(1,h/4)·8`; RGB565 = `Σ w·h·2`; RGBA8 = `Σ w·h·4`; R8 = `Σ w·h·1`
  (проверено `procedural_textures.md` §7). 512² DXT1 = 174 776 Б; 256² DXT1 = 43 704 Б; страница LM 512²
  RGB565 = 512·512·2 = 524 288 Б.
- Люксели: при `luxels_per_meter = d` площадь поверхности `A` м² даёт ≈ `A·d²` люкселей (+ pad 2 текселя на
  чарт, эффективность skyline ~60–70%). Одна страница 512² = 262 144 люкселя → при d=8 (шаг 12.5 см) грубо
  2 600–2 900 м² полезной площади с учётом паддинга; при d=4 — ~10 000–11 500 м², при d=6 — ~4 600–5 200 м².
  Рекомендация: земля/террейн `d=4–6`, крупные здания `d=8`, ворота/герои `d=16`; суммарно ≤8 страниц 512²
  (≤4 МиБ LM). Пример: арена 160×160 м (25 600 м²) при `d=4` требует ~100k+ люкселей только по земле, но
  земля — не весь AABB, а видимая геометрия; в любом случае **обязателен расчёт по реальным площадям** в T-039
  (`ceil(Σ люкселей / площадь страницы)`), иначе риск превысить 8 страниц. Запасной ход: `lightmap.mode:
  "vertex"` для мелких/повторяемых объектов и/или снижение `luxels_per_meter` у крупных поверхностей.
- VRAM-бюджет `V-41` (≤96 МБ) = known LM pages + 8 МиБ фиксированных буферов + текстуры/геометрия; при
  текстурах ≤7 МБ и LM ≤4 МБ запас огромный; главное — не тащить RGBA8 512² пачками и не плодить страницы.

### 5.3 Проверки геометрии/маршрута (для T-039/40/41)

- Существующие: V-04 (bounds+8), V-11 (сфера 0.16 vs коллайдеры), V-12 (видимость первого CP — только race),
  G1–G9 (ворота — если использовать `gates[]`), V-20/V-21/V-22 (race-путь), V-10 (пол — только race), V-37,
  V-39. Для freestyle без `gates[]` G/V-20/V-21/V-22/V-10/V-12 не срабатывают.
- Рекомендуемые новые проверки (валидатор 1.1/T-039): `T-01…T-10` по `track` (§4.3); `F-01` пол под
  спавном/точками `track` (луч вниз ≤30 м из спавна и узлов маршрута); `F-02` коридор старта ≥10–15 м без
  коллайдеров; `F-03` достижимость узлов `track` по прямой (LOS сферой/цилиндром радиуса `radius_m`) как
  **warning** (не error, т.к. маршрут — ориентир); `F-04` все объекты/коллайдеры внутри `bounds` (уже V-04);
  `F-05` коллайдеры не пересекаются >1 мм (V-09 для box/convex; trimesh — после ассетов); `F-06` бюджеты по
  реальным `.mtmesh`/`.mttex` (V-23/24/27/28/29) и `draw_calls` по stats (T-042).

---

## 6. Данные и форматы

### 6.1 `level.json` 1.1 (проект; фрагмент — `level_schema_1_1.delta.proposed.json`)

- `format_version`: `"1.0"` | `"1.1"`; MVP-уровни могут быть `"1.1"`, старые фикстуры `"1.0"` валидны.
- Корень: те же `meta`, `world`, `static_geometry`, `props`, `spawn_points`, `colliders`, опц. `gates/checkpoints/
  triggers/audio_emitters/nav/editor_hints`; `race` — необязателен в 1.1 (в MVP `{}` или отсутствует); новый
  опциональный `track`.
- `meta.mode` для MVP — `"freestyle"`; `meta.class` — `"5inch_open"`/`"5inch_freestyle"` по уровню; лицензия
  `"CC0-1.0"`; `author` — агент/роль.
- `world.bounds` — playable AABB; `world.geometry_mode` — `"grid"` (рекомендация MVP для обоих уровней, см. Q8);
  `world.out_of_bounds` — проект (§4.5).
- `material_ref` (1.1): добавляются `diffuse`/`detail` (`tex://...mttex`); приоритет — `id`+`diffuse` из
  каталога/манифеста, inline-поля — для уникальных материалов.
- `props[]` (1.1): одна из форм — legacy (`mesh`+`material`) или `prefab` + `transform` (+ `material_patch`,
  `collider`, `static`, `shadow`, `animation`, `lod`). `static_geometry[]` — аналогично (+ `lightmap`,
  `collision`, `flags`).
- `track` (1.1): `id`, `name`, `description`, `kind` (`loop|slalom|freestyle_route|corridor`), `track_version`,
  `closed`, `route.nodes[]` (`id`, `kind` (`gate|waypoint|turn|marker`), `position`, `pass_direction?`,
  `prop?`, `radius_m?`, `tags?`), `elements[]` (та же форма, что `prop_1_1` с `role`), `tags`, `extensions`
  (зарезервировано, MVP игнорирует). Никакой механики/таймера/очков.

### 6.2 Каталог props (проект; `props_catalog.schema.proposed.json`)

- Индекс `catalog.json`: `schema:"mt_props_catalog-1.0"`, `format_version:"1.0"`, `catalog_id`, `props[]`
  (отсортировано по `id`: `id`, `uri`, `path`, `type`, `version`, `tags`, `manifest_hash`), `catalog_hash`.
- Манифест `prop.json`: `schema:"mt_prop-1.0"`, поля §4.4; `version` semver; `files[]` с `content_hash`/
  `file_hash`/`size_bytes`; `provenance` с `spec_hash`/`seed`; без дат/абсолютных путей.
- Канонизация/хеши: JSON UTF-8 без BOM, ключи отсортированы, компактно, `%.9g`, LF; `manifest_hash` =
  xxHash64 канонического JSON без поля `manifest_hash` (по аналогии с `report_hash`); `content_hash`/`file_hash`
  бинарей — xxHash64 seed 0 (как `.mtmesh`/`.mttex`/`.mtlvl`). Два прогона генерации `cmp` = 0.
- Версионирование: `format_version` мажор/минор; `version` объекта semver; изменение геометрии/коллайдера/
  якоря/материала → bump версии и пересборка уровней; удаление — только после отсутствия использований
  (реестр использований — опционально, T-038 может писать `used_by` или не хранить).

### 6.3 Совместимость `.mtlvl` и фикстур

- MVP: `.mtlvl` остаётся **v1** (заголовок 128 Б, 24 секции канона, неизвестные теги игнорируются загрузчиком).
  Файлы без `track`/`prefab` компилируются как раньше: фикстура `example_level.json` → 15816 Б,
  `content_hash=0x7a2a3b5f73850db7`, `source_hash=0xe60c85054bfe1557` (проверено). Тест `mtool_mtlvl`
  требует точного совпадения — сохранить.
- Новые уровни с `prefab` разворачиваются в существующие секции `MATL`/`MESI`/`MESD`/`TEXI`/`TEXD`/`SURF`/
  `PROP` — бинарный формат не меняется; `track` в MVP не компилируется.
- После появления реального LOD/света/текстур: `MESD` по-прежнему LOD0, `MESI.lod_next` — цепочка мешей;
  `SURF.index_count` можно заполнять (загрузчик уже понимает и 0=весь меш, и явный диапазон), но это
  отдельное изменение с пересборкой фикстуры/тестов (T-039).

### 6.4 Проект будущей секции `TRCK` (пост-MVP, только для планирования)

Если трассу понадобится выносить в `.mtlvl` (а не только JSON/рантайм): новая секция `TRCK` (version 2 или
новый тег при обратно-совместимом загрузчике) с массивом узлов: `node_id u32`, `kind u8` (`gate|waypoint|turn`),
`flags u16`, `position f32[3]`, `pass_direction f32[3]`, `radius_m f32`, `prop_id u32`/`gate_id u32`,
`order u16`, `reserved u32`; заголовок секции — `closed u8`, `node_count u16`, `track_id_hash u32`,
`reserved`. Механика (таймер, порядок, рекорды) — в `mt_app` после MVP; в MVP не реализуется, поля не
кодируются. Версия `.mtlvl` при добавлении секции — 2, загрузчик принимает 1 и 2 (`RR_LEVEL_VERSION`), старые
сборки игнорируют неизвестный тег или отвергают версию — решение фиксировать ADR после MVP.

### 6.5 Отчёт валидатора (текущий и желаемый)

Сейчас `validate --json` выводит массив `{code, severity, path, message, measured, limit}` (проверено на
фикстуре: 0 errors, 21 warnings). Для MVP достаточно; желательно (T-039, не блокирует) добавить
`category`, `unit`, `fix_hint` и сводку/`report_hash` по образцу `research/09/tool_specs.md` §6; при
внедрении 1.1 — новые коды `T-01…T-10`, `F-01…F-06` с severity `error`/`warning` по таблице §4.3/§5.3.

---

## 7. Производительность

### 7.1 Что уже измерено (факты)

- `mt_gl_smoke --bench` на Windows RX 550, synthetic-сцена (2 меша/24 tris, 2 текстуры, 1 лайтмап 256²,
  1 SURF+1 PROP): 640×360 — 0.101–0.123 мс/кадр (8 150–9 871 FPS); 1280×720 — 0.236–0.242 мс/кадр
  (4 130–4 231 FPS); `draw_calls=3`, `triangles=26`, `batches=3`, `state_changes=7`, `texture_bytes=149 504`,
  `buffer_bytes=1 680`, `vram_estimate_kb=9 000` (RT-оценка) → суммарно ~8.93 МиБ; `NO_POST` (без поста/OSD/UI).
- CPU `rr_ref` 1280×720 на той же фикстуре: медиана 58.0 мс wall-clock (включая запуск процесса и PNG),
  640×360 — 27.6 мс. Это эталон/CI-инструмент, не бюджет 60 FPS.
- Golden SSIM `rr_ref` vs GL на 9 ракурсах: mean 0.999834, min 0.999696, outlier ≤0.0052 % (D-32); это
  подтверждает паритет рендеров на synthetic, но не производительность реальных уровней.
- Вердикт `docs/perf/render_retro.md` §15.4: PASS только для synthetic; **бюджет Stage 3 для реальных
  сцен A/B/C — PENDING** (нужны T-040/41/42).

### 7.2 Бюджеты MVP и метод проверки

| Метрика | Лимит MVP | Как проверять | Запас/примечание |
|---|---:|---|---|
| Треугольники уровня | ≤150 000 (цель 50–100k; уточнить PO) | `mtlvl_build info --json` (`tri_count`), `V-23` после `--asset-dir` | ориентир 02/03: 60–90k; тяжёлое — террейн/здания |
| Треугольники в кадре | ≤150 000 (V-24) | `rr_stats.triangles` (rr_ref/GL), оценка по fog/frustum | при 18k terrain + 40k статики + 20k пропов — с запасом |
| Draw calls | ≤250 | `rr_stats.draw_calls` на реальной сцене; ручной подсчёт видимых `SURF`+`PROP` | текущий рантайм: 1 элемент = 1 DC; цель ≤150–200 объектов в уровне/в кадре |
| VRAM текстур | ≤64 МБ | `info --json` (`texture_bytes`), `rr_stats.texture_bytes`, `V-27` | при 20×512² DXT1 ≈ 3.5 МБ — запас ×18 |
| VRAM всего | ≤96 МБ (V-41) | валидатор + `rr_stats.vram_estimate_kb` (RT) | LM ≤4 МБ + буферы 8 МиБ + текстуры/геометрия |
| Геометрия | ≤24 МБ | `info` (`geometry_bytes`), `V-28` | 60–90k tris × 32 Б ≈ 2–3 МБ вершин |
| Лайтмапы | ≤8 страниц 512² (≤4 МиБ), ≤16 в компиляторе | `info` (`lightmap_count`/`lightmap_bytes`), `V-26` | считать по площадям в T-039; запасной ход — vertex-lit |
| Меш вершин | ≤60 000 | `.mtmesh`/`V-29` | террейн 96×96 = 9 409 вершин |
| Динамические пропы | ≤24 | `V-30` | флаги/анимации; остальное static |
| 60 FPS | ≤16.67 мс/кадр 1280×720 | `mt_gl_smoke --bench N` на RX 550/целевой GPU, с постом (Stage 4) | сейчас на synthetic 0.24 мс; реальные сцены — T-042 |
| `.mtlvl` размер | 1.5–5 МБ на уровень (ориентир) | `ls`/`info` (`file_size`) | 2 уровня ~3–10 МБ ≪ 100 МиБ |
| Размер пакета | <100 МиБ (C6) | `check_size.py` при сборке пакета (Stage 4/6) | запас многократный |

Оценки (явно помечены): pure-Python генерация 512² текстуры с 5 октавами шума и DXT1 — порядка 2–5 с на
текстуру на CPU класса i5-7500 (без numpy; research/09 даёт 0.5–1.2 с с numpy — неприменимо); 16–24 текстуры
как `gen-texture` → ~1–2 мин однократно, приемлемо для офлайн-сборки. Точное время измерить в T-038.

---

## 8. Детерминизм и надёжность

- **Канон детерминизма** (`research/CONSTRAINTS.md` §4 R1–R15): только `float32` в горячем пути симуляции;
  offline-тулинг может использовать double, но байт-влияющие генераторы обязаны быть воспроизводимыми:
  собственные детерминированные `sin/cos/atan2` (без libm) или целочисленные хеши/полиномы, PCG32+SpliMix64
  от явного seed, стабильные сортировки по id, канонический JSON (`%.9g`, LF, без BOM), запрет `time/random/
  os.urandom/getenv` в генераторах, LE-сериализация, xxHash64.
- **Компилятор `.mtlvl`** уже детерминирован: два прогона `compile` байт-в-байт, `content_hash`/`source_hash`
  воспроизводимы; `source_hash` по каноническому JSON; `check-source` ловит рассинхрон JSON↔бинарь (T-009,
  `mtool_mtlvl` проверяет). **Сохранить инвариант**: файл 1.0 без `track`/`prefab` компилируется тем же
  байтовым выводом; регрессию проверять тестом `mtool_mtlvl` (фикстура 15816 Б).
- **Генераторы T-038:** правила из `research/09/report.md` §8 адаптировать под stdlib (без numpy: запрет
  BLAS-вопросов снимается, но появляется риск медленного кода; суммы — фиксированный порядок; только
  elementwise-арифметика Python float с явным квантованием в `f32`/упаковку `struct`); PNG без `tIME`/текстовых
  чанков; `.mttex`/`.mtmesh` с xxHash64-трейлером; `spec_hash`; два прогона `cmp`; тесты на отсутствие
  `time/random`.
- **Валидатор/отчёты:** детерминированный порядок issues, без абсолютных путей (сейчас `--json` содержит
  пути JSON Pointer; сообщения стабильны); `--report` атомарная запись. Добавить `report_hash` при расширении
  (T-039) — не блокирует MVP.
- **Надёжность процесса:** `mtlvl_build` пишет атомарно (`*.tmp` + `os.replace`), при ошибке файл не создаётся;
  `mtool preview` перезапись только с `--force`; фикстуры/golden менять только отдельным согласованным PR
  (как D-29/D-30); `research/` не трогать; все артефакты — с хешами в PR.
- **Тесты/golden для T-040/41:** `validate` 0 errors; `compile` ×2 байт-в-байт; `content_hash`/`source_hash`
  зафиксированы в тесте/отчёте; `check-source` OK; `mtool preview map` (и `ref` при наличии `mt_ref_render`)
  с фиксированной камерой; `rr_ref_hash`/SSIM для T-042; негативные тесты схемы 1.1 (track/prefab/out_of_bounds,
  дубли id, отсутствующий prefab, выход за bounds) — в `tests/tooling/`.

---

## 9. Риски

| Риск | Вероятность | Влияние | Смягчение |
|---|---|---|---|
| Текстуры не попадут в рендер: `MATL.diffuse_tex` не заполняется компилятором | Высокая (факт) | Высокое: «полный визуал» не достигается, уровни серые | T-039: `material_ref.diffuse/detail` или `mat://` → TEXI-индекс; тест на реальном `.mtlvl` (не только synthetic-патч) |
| Нет сборщика `.mtbs` / `--lightmap-dir`: лайтмапы только synthetic/256² | Высокая (факт) | Высокое: тени/свет не запечены, страницы не соответствуют 512² | T-039: сборка `.mtbs` из level+assets, вызов `mtbake`, упаковка `lm_index`→LMPI/LMPD, SURF.lightmap_rect; ограничить ≤8 страниц |
| Draw calls превысят 250: каждый PROP/SURF = draw call | Высокая | Среднее–высокое: 60 FPS/бюджет | Лимит визуальных объектов в конвенциях (≤150–200), замер `rr_stats` в T-042, при необходимости задача merge статики |
| Число LM-страниц >8 при 512² и 8 люксель/м | Средняя | Среднее: `V-26` error/пересборка | Расчёт площадей в T-039; снижать `luxels_per_meter` (4–6) для грунта/больших плоскостей, vertex-lit для мелочи, бюджет страниц в задании контента |
| WebGL1 не загрузит DXT1 `.mtlvl` в Stage 5 | Средняя | Высокое на Stage 5 (не блокер Stage 3) | Зафиксировать R-05: ETC1/RGBA4444 в `.mttex`/компиляторе/загрузчике или web-сборка; не ухудшать текущий desktop-путь |
| Pure-Python генераторы медленные/недетерминированные | Средняя | Среднее: долгая сборка/CI | Строгий stdlib-дизайн, фиксированные seed/потоки, тесты детерминизма ×2, бюджеты времени в T-038; кэш не обязателен для 2 уровней |
| Схема 1.1 и prefab-резолв ломают существующие фикстуры/тесты | Средняя | Высокое: регрессия золотых хешей | Аддитивность: 1.0 валиден, файл без track/prefab компилируется байт-в-байт; регрессионный тест `mtool_mtlvl`/фикстура 15816 Б; новые коды только для 1.1 |
| Смешение `gates[]` и визуальных ворот → ошибки V-03/V-20/G-* | Средняя | Среднее: трата времени агентов | Чёткая конвенция: MVP free-flight без `gates[]`; ворота — `props[]`; проверка `validate` в цикле |
| Агенты 02/03 упрутся в нехватку инструментов и начнут обходить (ручная правка бинарей/кода) | Средняя | Высокое: нарушение зон/недетерминизм | Сначала T-038/39; заявки через оркестратора (R-01…R-07); запрет ручной правки `.mtlvl`/`.mtmesh`/`.mttex` в промптах; «стоп и вопрос» при пробеле |
| BSP-режим для `bando` без фикстурного покрытия | Средняя | Среднее: PVS/визуальные баги | Рекомендация: `geometry_mode:"grid"` для обоих MVP-уровней (Q8); BSP — после покрытия тестами |
| `out_of_bounds`/respawn не реализованы в рантайме Stage 3 | Высокая | Среднее: требование PO не выполнено в Stage 3 | Поля/дефолты в схеме 1.1 + отдельная задача Stage 4 (R-06); в Stage 3 — невидимые стены не проверяются, указать как открытый хвост |
| Расхождение `rr_ref` и GL на реальных текстурах/свете (tint/uv/emissive/lightmap_rect/mip) | Средняя | Среднее: SSIM/визуал T-042 | R-04 в T-042: привести GL-путь к паритету; порог 0.98 не ослаблять (D-32) |
| Ошибки в `research/09` шаблонах (race/таймер) попадут в контент | Средняя | Среднее | §4.8 — использовать как чек-лист «не брать»; промпты 02/03 с явными запретами |
| `--synthetic-lightmaps` попадёт в поставку вместо реального bake | Низкая | Высокое: фейковые лайтмапы | Явный критерий T-039/40/41: `lm_index.json`/`bake_report.json` от `mtbake`, `LMPI/LMPD` из `--lightmap-dir`; synthetic — только тесты |

---

## 10. Рекомендации и план проверки/внедрения

> Рекомендации — вход для решения оркестратора/product-owner, а не само решение.

### 10.1 Рекомендации (сводно)

1. **Формат:** принять аддитивную схему `1.1` (JSON, без смены языка) с `track`, `prefab://`, `world.out_of_bounds`,
   `material_ref.diffuse/detail`; хранить схему вне `research/` (напр. `levels/_schema/` или `tools/schemas/`),
   валидатор/компилятор принимают `1.0` и `1.1`, файл 1.0 без новых полей компилируется байт-в-байт.
2. **MVP-контент:** оба уровня — `mode:"freestyle"`, `race:{}` (или без `race` в 1.1), без `gates[]`/`checkpoints[]`/
   race-триггеров; ворота/флаги — `props[]` (каталог); `track` — опционально, только маршрут-ориентир без
   механики; элементы трассы `race_ring` — хардкод в `level.json` (PO).
3. **Каталог props:** каталог `assets/props/` (`catalog.json` + `prop.json` + `.mtmesh`/`.mttex` + `gen/*`),
   схема из `props_catalog.schema.proposed.json`; shared-объекты — ворота, контейнеры, рампы, флаги, бочки,
   деревья/кусты; уникальные меши уровня — в `levels/<id>/`.
4. **Инструменты:** T-038 — stdlib-генераторы (`gen-texture`, `gen-mesh`), каталог+резолвер, CLI-обёртка
   `mtool validate/compile/info/check-source` (или закрепление `mtlvl_build.py validate`); T-039 — `.mtbs`-сборщик +
   `bake-lightmaps`/`bake-level` (минимум) + `mtlvl_build --lightmap-dir` + привязка `MATL.diffuse_tex` + валидатор
   с ассетами/prefab/track; R-04 (GL-паритет) — в T-042; R-05 (web-форматы) и R-06 (OOB/respawn) — отдельные
   задачи Stage 5/4.
5. **Бюджеты:** принять трактовку ≤150k tris на уровень (цель 50–100k), ≤250 DC по `rr_stats` (практический
   ориентир ≤150–200 видимых объектов), VRAM текстур ≤64 МБ, ≤8 страниц LM 512², 60 FPS подтверждать в T-042.
6. **Коммит/пакет:** коммитить `level.json` + `gen/*` + `assets/props/**` манифесты/спеки + `.mtlvl` + golden-хеши;
   PNG-примеры — в папке исследования по заявке; пакет <100 МиБ проверить на Stage 4.
7. **Процесс:** T-038 и T-039 — отдельные PR с зонами; T-040 и T-041 могут идти параллельно после приёмки
   T-038/T-039 (разные папки `levels/race_ring/` и `levels/bando/`, общий каталог props — только чтение/через
   заявку); T-042 — после обоих; ревью-гейты §4.6; независимый аудит Stage 3 — после T-042.

### 10.2 Уточнённый план T-038…T-042 (для STATUS/постановки)

| ID | Объём (уточнено ресерчем 01) | Зона/владелец | Зависит | Гейты/приёмка |
|---|---|---|---|---|
| **T-038** | (1) stdlib-модули детерминированной математики/шума/PNG/DXT1/mtmesh/mttex; CLI `mtool gen-texture` (PNG+`.mttex`, 256/512, mip, seam, PSNR) и `mtool gen-mesh` (box/terrain/gate/container/ramp/building/flag/pole/tree, UV0/UV1, вершины, LOD0; опц. LOD1/2 в `.mtmesh`); (2) формат каталога props `mt_props_catalog-1.0`/`mt_prop-1.0`, генерация `prop.json`/`catalog.json` и prefab-резолвер (библиотека); (3) схема уровня 1.1 (файл вне `research/`, дельта track/prefab/out_of_bounds/material.diffuse) + поддержка `format_version` 1.0/1.1 в валидаторе/компиляторе; (4) CLI-обёртка `mtool validate/compile/info/check-source`; (5) тесты детерминизма ×2, негативные, golden; существующая фикстура 15816 Б без изменений | Dev-H (`tools/`, новые модули/схемы, `tests/tooling/`, CMake) | ресерч 01 | `mtool_mtlvl`/новые тесты PASS; `gen-*` ×2 `cmp`=0; фикстура байт-в-байт; stdlib-only; no time/random; `check_*`; без новых зависимостей |
| **T-039** | (1) сборщик `.mtbs` v1 из `level.json` + `.mtmesh`/`.mttex`/материалов (трансформы, albedo, чарты/uv1, свет/настройки); (2) `mtool bake-lightmaps` (вызов `mtbake`, `lightmaps/lm_index.json`/`page_NNN.bin`) и минимальный `mtool bake-level` (validate → [ассеты] → bake → compile → validate binary → 2× детерминизм → отчёты); (3) `mtlvl_build compile --lightmap-dir` (реальные LMPI/LMPD, SURF.lightmap_page/rect); (4) `MATL.diffuse_tex`/`detail_tex` из `material_ref.diffuse/detail` или `mat://` манифеста (TEXI-индекс); (5) валидатор: `--asset-dir`/`--props-dir`, проверки prefab/track (`T-01…T-10`), ассетные бюджеты V-23/24/27/28/29/41 без warning-пропусков, `F-01/F-02/F-03`; (6) preview track-оверлей (опц.); фикстура 1.0 байт-в-байт (при `--asset-dir` синтетический тест отдельно) | Dev-H/Dev-D (`tools/`, `tools/mtbake/` при необходимости, `tests/`, `src/render/` только если нужен lightmap_rect/валидатор) | ресерч 01, T-038 | `mtbake` на реальном `.mtbs`; `lm_index`/`bake_report`; `.mtlvl` с ненулевыми MATL.diffuse/TEXI/LMPI; `rr_ref` видит текстуры/свет; тесты; фикстура без изменений |
| **T-040** | Контент `race_ring`: `levels/race_ring/level.json` (1.1, freestyle, арена 150–250 м, замкнутый маршрут через визуальные ворота-пропы, `track` опционально), генераторы/спеки, каталог-объекты, `.mtlvl`, `validate` 0 errors, бюджеты ≤150k tris/≤250 DC/VRAM≤64 МБ/LM≤8, preview-карта + ref-ракурсы, golden `content_hash`/`source_hash`, тесты `levels/race_ring` | Dev-H/Dev-D (`levels/race_ring/`, `tests/`) | T-038, T-039 | 0 errors; бюджеты по факту; 2× compile `cmp`; preview просмотрен; golden в тестах; без ручных правок бинарей |
| **T-041** | Контент `bando`: `levels/bando/level.json` (1.1, freestyle, промзона/стройка, разнообразные пролёты/ориентиры: тоннели/арки/узкие проходы/высота), те же требования; `geometry_mode` — по договорённости (рекомендация grid) | Dev-H/Dev-D (`levels/bando/`, `tests/`) | T-038, T-039 | как T-040; отдельный golden |
| **T-042** | Приёмка рендера реальных уровней: `mt_ref_render`/`mt_gl_smoke` для 9+ ракурсов каждого уровня, golden/SSIM ≥0.98/outlier≤0.5%, `mt_gl_smoke --bench` на сценах A (race_ring), B (bando), C (сводная/нагрузочная) — фактические DC/tris/VRAM/FPS; исправление паритета `tint/uv/emissive/lightmap_rect`/mip в GL-пути (если проявится); `check_*`/ctest; `docs/perf/render_retro.md`/handoff | Dev-D/Dev-G (`src/render/` при багах, `tools/mt_gl_smoke.c`, `tests/tooling/`, `docs/perf/`, `docs/handoff/`) | T-040, T-041 | факт ≤250 DC, ≤150k tris, VRAM ≤64 МБ текстур, 60 FPS (или честный протокол среды/llvmpipe при отсутствии GL); SSIM; отчёты/доки |

Параллелизм: T-038 → T-039 (T-039 может начать с synthetic `.mtmesh`, но интеграция после T-038; при
параллельном запуске — жёсткое разделение файлов: T-038 не трогает `tools/mtlvl_build.py`/`mtlvl_schema.py`/
`mtool.py`? Кроме CLI-обёртки — лучше отдать обёртку T-039; T-038 пишет новые модули и схемы, T-039 подключает).
T-040/T-041 параллельно после приёмки T-038/T-039, общий каталог — только чтение. T-042 после обоих.

### 10.3 Открытые вопросы Product Owner / оркестратору

- **Q1.** Подтвердить: «≤150k tris» — это лимит **на уровень** (цель 50–100k), а не только на кадр?
  (Канон V-23/V-24: 400k/150k; PO-формулировка строже — трактуем как уровень.)
- **Q2.** `meta.mode` для `race_ring`: подтвердить **`freestyle`** (без `gates[]`/`checkpoints[]`/race-механики;
  визуальные ворота — `props[]`), чтобы не тянуть race-проверки? Или нужен `mode:"race"` с формальными
  чекпоинтами без таймера?
- **Q3.** Политика `track` в MVP: подтвердить вариант **A** (опциональный метаданный слой в схеме 1.1,
  `.mtlvl` v1 без изменений, механика — после MVP; MVP-уровни могут иметь/не иметь `track`)?
- **Q4.** Схема 1.1: подтвердить аддитивный минор с размещением новой схемы **вне `research/`** (read-only архив)
  и приём `format_version` `1.0`/`1.1`; старый `example_level.json` компилируется байт-в-байт?
- **Q5.** Каталог props: подтвердить схему `prefab://` + пути `assets/props/<namespace>/.../prop.json` +
  `catalog.json`; кто владелец каталога в Stage 3 (T-038 создаёт формат/резолвер; T-040/41 добавляют
  shared-объекты по заявке или включить в T-038 минимальный набор ворот/контейнеров/рамп/флагов)?
- **Q6.** `bando geometry_mode`: `grid` (рекомендуется для MVP — покрыт тестами/фикстурами) или `bsp`
  (интерьеры ангаров; меньше тестового покрытия)? Или `grid` + ангары-меши как статика?
- **Q7.** Лайтмапы: подтвердить **реальный `mtbake`** (не `--synthetic-lightmaps`) как критерий Stage 3 и бюджет
  ≤8 страниц 512² на уровень; допустимо ли `lightmap.mode:"vertex"` для крупных/мелких объектов, если 8 страниц
  не хватает?
- **Q8.** Web-текстуры (Stage 5): достаточно ли на Stage 3 подготовить desktop DXT1 `.mtlvl`, а ETC1/RGBA4444
  для WebGL1 сделать отдельной задачей Stage 5? Или нужен web-формат уже сейчас (влияет на генераторы/компилятор)?
- **Q9.** Draw calls: принять конвенцию «≤150–200 видимых `SURF`+`PROP`» на MVP (без merge статики), или
  поручить отдельной задаче merge статических пропов в компиляторе/рантайме?
- **Q10.** `world.out_of_bounds`: принять проект полей 1.1 (`warning_distance_m`, `respawn_after_s` 5–10,
  `respawn_point`, `warning_message_key`) и задачу Stage 4 на невидимые стены/предупреждение/respawn? В Stage 3
  достаточно полей/дефолтов или стены нужны уже в Stage 3?
- **Q11.** CLI: принимать ли `mtlvl_build.py validate` как «mtool validate» (T-039 добавит обёртку), или
  обёртка обязательна в T-038 для формулировки приёмки?
- **Q12.** Что коммитить в репозиторий: подтвердить `level.json` + `gen/*` + `assets/props/**` (манифесты/спеки)
  + финальный `.mtlvl` + тесты/golden; генерируемые `.mtmesh`/`.mttex` не коммитить (пересобирать и сверять
  `.mtlvl` побайтово) или коммитить для удобства? PNG-примеры 10–20 — в папках исследований (не в пакете)?
- **Q13.** Размещение схемы 1.1 и prefab-резолвера в репо (имя каталога `levels/_schema/` vs `tools/` vs
  `schemas/`) — решение оркестратора/архитектора.
- **Q14.** Запрос на генерацию PNG-примеров для 02/03 (10–20 PNG, stdlib-генераторы): заявку оформлять
  сейчас после 01 или 02/03 подадут свои `texture_request`? Кто и куда коммитит PNG (папка исследования 02/03)?
- **Q15.** Подтвердить отказ от `registry`/`diff`/`--full`/V-32 на Stage 3 (оставить пост-MVP), чтобы не
  раздувать T-038/T-039.

---

## 11. Источники

**Проверенное (репозиторий и локальные прогоны):**
- `docs/PRODUCT_DECISIONS.md` — B8 (свободный полёт, гонка/таймер после MVP), уровни MVP `race_ring`/`bando`,
  визуальный стиль, рамка MVP; решения PO 2026-12-16 (в постановке и `docs/STATUS.md`/`docs/ORCHESTRATOR_LOG.md`
  L-058, `4661cc1`).
- `docs/STATUS.md` — «Уровни Stage 3 — план ресерча и реализации», T-038…T-042, D-24/D-28/D-29/D-30/D-31/D-32,
  «Открытые находки аудитов», «Ход работ».
- `docs/ORCHESTRATOR_LOG.md` — L-050…L-058 (включая ограничения `--synthetic-lightmaps`, MESD LOD0, draw-call
  бенч, паритет SSIM).
- `research/CONSTRAINTS.md` — C1–C10, §2 бюджеты, §3 единицы/оси, §4 R1–R15, §5 DAG, §6 соглашения.
- `research/05_graphics_levels/report.md` — §2.3 формат уровня, §5.2 лайтмапы, §5.4 LOD, §6.1/6.4/6.5 схема/ворота/
  валидатор, §7 перф, §8.2 CI, §9 риски; `level_schema.json` (полностью); `example_level.json` (полностью);
  `binary_format_mtlvl.md` (заголовок, секции, §5 хеши, §7 детерминизм, §8 версионирование); `perf_budget.md`
  (сводка §7); `mt_api_render_retro.h` (сверка с `include/mt_api/render_retro.h`).
- `research/09_ai_tooling/report.md` — §1, §3, §6 форматы/реестр, §7 перф, §8 детерминизм, §9 риски, §10 план;
  `tool_specs.md` §1–§9; `ai_agent_workflow.md` §1–§9; `procedural_meshes.md` §4–§14; `procedural_textures.md`
  §4–§13; `lightmap_baker.md` §3, §4, §5, §12.
- `include/mt_api/render_retro.h` — `RR_LEVEL_VERSION`, `RR_DRONE_ENVELOPE_R`, `rr_level_load/info/upload`,
  `rr_render_frame`, `rr_camera/rr_frame_desc`, `rr_ref_*`, `rr_level_raycast/overlap_sphere` (строки 38, 41,
  206-271, 391-430).
- `tools/mtlvl_build.py` — CLI/help 1.2.0, `compile_level` 1133+, `_parse_mtmesh` 975-1079, `_parse_mttex`
  1082-1118, `_collect_tex_refs` 957-972, MATL 1367-1391 (`diffuse_tex` 0xFFFFFFFF 1378-1379), MESD/MESI
  1393-1452, TEXI/TEXD 1454-1481, LMPI/LMPD 1483-1517, SURF 1533-1570 (index_count 0 1565-1566), PROP/OCTR
  1584-1627, CLI 2274-2310.
- `tools/mtlvl_schema.py` — `default_schema_path` 111-112, V-01 subset 143-220, семантика 650+, V-03 741-780,
  V-10 1500+, V-12 1169+, V-20 1239-1266, V-22 1366-1384, V-25 1576-1606, V-26 1609-1630, V-41 1631-1656,
  V-31 1655+; `BUDGET_CODES` 50.
- `tools/mtool.py` — `TOOL_VERSION` 56, `cmd_preview` 1708-1823, `build_parser` 1833-1863 (только `preview`).
- `tools/mtbake/mtbake.c`, `tools/mtbake/mtbake.h` — CLI `--scene/--out/--quality/--bounce/--jobs/--report/
  --no-hero/--bench`; `.mtbs` v1 (chart 84 Б), `MTB_MAX_PAGES 8`; `tests/tooling/test_mtbake.py` — единственный
  построитель `.mtbs` (тестовый).
- `src/render/rr_core.c` — PROP сбор 3165-3239, `frame_same_batch` 3291-3297, `frame_emit_batch` 3518-3636
  (draw_calls/инстансы), отсутствие обхода GATE/CKPT/TRIG; `src/render/rr_level*.c`, `docs/handoff/render_retro.md`
  §T-009/T-025/T-026/T-028/T-030/T-031/T-037, `docs/perf/render_retro.md` §15.3–15.4, §16.
- `tests/fixtures/rr_ref/make_synthetic.py` — патч MATL.diffuse_tex/SURF.index_count после компилятора; формат
  `.mtmesh`/`.mttex` synthetic; `tests/fixtures/mtlvl/example_level.{json,mtlvl}`.
- Локальные прогоны (`docs/current_research/01_levels_common/verification.md`):
  `python tools/mtool.py --help` (только preview); `python tools/mtlvl_build.py --help` (1.2.0);
  `validate tests/fixtures/mtlvl/example_level.json --json` → 0 errors / 21 warnings; `compile` → 15816 Б,
  `content_hash=0x7a2a3b5f73850db7`, `source_hash=0xe60c85054bfe1557`; временный freestyle-уровень → 0 errors,
  compile 1624 Б; негативные тесты: `track` → V-01 error, `gates[]` без `checkpoints[]` → V-03 error.

**Внешние источники (дата обращения 2026-12-16):**
- The Level Design Book, «Metrics» — `https://book.leveldesignbook.com/process/blockout/metrics` (прочитано
  целиком через webfetch): метрики игрока/строительные метрики, «metrics zoo», важность blockout и
  плейтеста, внутренняя согласованность масштаба, метрики — инструмент, а не догма. Использовано в §4.6/4.7.
- The Level Design Book, «Playtesting» — `https://book.leveldesignbook.com/process/blockout/playtesting`
  (поисковая выдача, fetch не выполнялся — помечено как менее проверенное): цикл плейтеста на этапах blockout/
  layout/art pass.
- arXiv, «Developing LLM-based Multi-Agent Systems in Software Engineering: A Mixed-Method Experience Report»
  — `https://arxiv.org/html/2608.11965` (поисковая выдача, помечено): важность выбора ролей, координации и
  специализированных агентов; использовано как ориентир для §4.6, не как нормативный источник.
- Valve Developer Community, «Level Design» — `https://developer.valvesoftware.com/wiki/Level_Design`
  (fetch заблокирован антибот-защитой; не цитируется как факт).

**Не проверено (оценка/предположение; как проверить):**
- Время pure-Python генерации 512² текстуры 2–5 с и время сборки двух уровней ~1–3 мин — оценка по числу
  операций; измерить в T-038 на целевом CPU.
- Оценка «≤150–200 видимых объектов = ≤250 draw calls» — следует из кода (1 элемент = 1 DC), но реальное
  число видимых после frustum/fog/PVS нужно замерить `rr_stats` в T-042.
- Оценка эффективности skyline-упаковки лайтмапов 60–70% — типичная, не измерялась на конкретных сценах;
  проверить в T-039 на реальных поверхностях.
- Влияние `world.out_of_bounds`/respawn на геймплей и точные пороги warning_distance — продуктовое решение
  (Q10).
- Время загрузки/память `.mtlvl` на WebGL1 для реальных уровней — не измерялось; проверить в Stage 5.
- Лицензионная/правовая оценка внешних FPV-симуляторов/вики не проводилась (ассеты не копируются; см.
  `texture_request_template.json` — только собственная генерация).
- Влияние `MESD` только LOD0 на реальную производительность пропов — не измерялось; при необходимости
  отдельная задача экспорта LOD.

---

## Приложения

Файлы в рабочей папке `docs/current_research/01_levels_common/`:
- `level_schema_1_1.delta.proposed.json` — проект аддитивных дополнений к схеме 1.0 (`track`, `prefab`, `out_of_bounds`,
  `material_ref.diffuse/detail`, формы `prop_1_1`/`static_geometry_item_1_1`).
- `props_catalog.schema.proposed.json` — проект схем каталога `mt_props_catalog-1.0` и манифеста `mt_prop-1.0`.
- `prop_manifest.gate_square_2m.example.json` — пример манифеста ворот (исследовательский, не реальный ассет).
- `props_catalog.index.example.json` — пример индекса каталога.
- `level_with_track.example.json` — пример free-flight уровня 1.1 с воротами-пропами, `track` и `out_of_bounds`.
- `texture_request_template.json` — шаблон заявки на генерацию примеров-PNG (stdlib, MIT, параметры, бюджеты).
- `verification.md` — команды и результаты проверок, ссылки на строки кода.


