# tool_specs.md — спецификация CLI `mtool` и контракты отчётов

Версия документа: 1.0 (2026-12-15). Инструмент: `mtool 1.0.0` (`tools/mtool/`), `mtbake 1.0.0` (C11).
Связанные документы: `report.md`, `procedural_meshes.md`, `procedural_textures.md`,
`lightmap_baker.md`, `ai_agent_workflow.md`, `../05_graphics_levels/level_schema.json`.

## 1. Общие соглашения

**Вызов.** `python3 tools/mtool/mtool.py <command> [args] [options]` (в CI — именно так; локально
допустим console-script `mtool` после `pip install -e tools/mtool`). Порядок глобальных опций —
до или после подкоманды.

| Глобальная опция | Env | Назначение |
|---|---|---|
| `--toolchain-dir DIR` | `MTOOL_TOOLCHAIN_DIR` | каталог C-бинарников (`mtbake`, `mtlvl_validate`, `mtlvl_build`, `mt_ref_render`); по умолчанию `build/tools` |
| `--cache-dir DIR` | `MTOOL_CACHE_DIR` | кэш бейка/временные файлы; по умолчанию `~/.cache/mtool` (Windows `%LOCALAPPDATA%\mtool\cache`) |
| `--jobs N` | `MTOOL_JOBS` | потоки бейка, 1…64, по умолчанию `min(4, cpu_count)`; на байты не влияет |
| `--json` | — | машиночитаемый конверт `mt_envelope-1.0` в stdout, логи выключены |
| `--quiet` / `-q` | — | без прогресса в stderr |
| `--timing` | — | добавить `timing_ms` в stderr-лог (в отчёты и хеши НЕ входит) |
| `--log-file PATH` | — | дублировать stderr в файл (в хеши не входит) |
| `--no-color` | `NO_COLOR` | без ANSI-цвета в stderr |
| `--version`, `--help` | — | версия/справка, exit 0 |

**Контракт кодов возврата (обязателен для всех подкоманд и C-инструментов):**

| Код | Имя (`mt_tools.h`) | Смысл | Когда возвращается |
|---:|---|---|---|
| 0 | `MT_TOOL_OK` | успех | команда выполнена; для `validate` — 0 ошибок (warnings допустимы без `--strict`) |
| 1 | `MT_TOOL_EVALID` | validation failed | нарушение схемы/правил/целостности: V-01…V-41, G1…G9, расхождение registry-lock, `diff --check` при отличиях, неверный формат входного файла, ошибка аргументов CLI |
| 2 | `MT_TOOL_EBUDGET` | budget exceeded | превышен жёсткий бюджет: V-23…V-30, V-41; `RR_ERR_BUDGET` от `mtlvl_build`; страниц лайтмапа > `max_pages`; `budget_tris_lod0` меша; приоритет 2 выше 1 |
| 3 | `MT_TOOL_EIO` | io error | файл не найден/не читается/не пишется, отказ перезаписи без `--force`, отсутствует C-инструмент в toolchain, субпроцесс упал с чужим кодом/сигналом, нет места |
| 4 | `MT_TOOL_EINTERNAL` | internal error | непойманное исключение, нарушенный инвариант, нарушение детерминизма (`--check-determinism`), неподдерживаемая версия формата инструментом |

Примечания: (1) стандартный `argparse` для ошибок использования выходит с кодом 2 — в `mtool`
он перехватывается (`ArgumentParser.error`) и завершается кодом **1** (`MT-E-ARG`), чтобы не
смешиваться с бюджетом. (2) Если в отчёте есть и бюджетные, и обычные ошибки — итоговый код 2.
(3) C-инструменты Agent 05 (`mtlvl_validate`, `mtlvl_build`) используют те же коды 0/1/2/3/4.

**Потоки вывода.** stdout — результат (сводка или JSON при `--json`); stderr — прогресс, варнинги
и ошибки в формате `error: <CODE>: <message>`. Конверт ошибки при `--json`:
`{"schema":"mt_error-1.0","command":"<cmd>","exit_code":3,"error":"MT-E-IO-NOTFOUND","message":"…","context":{"path":"…"}}`.

**Коды ошибок инструмента (поле `error`):** `MT-E-ARG`, `MT-E-SCHEMA`, `MT-E-RULES`,
`MT-E-BUDGET`, `MT-E-IO-NOTFOUND`, `MT-E-IO-EXISTS`, `MT-E-IO-WRITE`, `MT-E-TOOL-MISSING`,
`MT-E-TOOL-FAILED`, `MT-E-FORMAT`, `MT-E-VERSION`, `MT-E-INTERNAL`, `MT-E-DETERMINISM`.

**Детерминизм отчётов.** Все JSON-отчёты: UTF-8 без BOM, LF, 2 пробела, фиксированный порядок
ключей (как в схемах), без timestamp, без абсолютных путей (только относительные POSIX),
float округляются до 6 значащих цифр (`r6`), `report_hash` = xxHash64 (seed 0) канонического
JSON без самого поля `report_hash`. Одинаковый вход → побайтово одинаковый отчёт.

**Запись файлов.** Только атомарная: `<target>.tmp` в том же каталоге + `os.replace`; для
каталогов — сборка в `<dir>.tmp-<pid>` и замена переименованием. При ошибке целевые файлы не
изменяются. Перезапись существующего файла без `--force` → exit 3 (`MT-E-IO-EXISTS`).

## 2. Внешние C-инструменты (контракт вызова)

| Бинарь | Владелец | Вызов `mtool` | Ожидаемый интерфейс |
|---|---|---|---|
| `mtlvl_validate` | Agent 05 | `validate`, `bake-level` | `mtlvl_validate --level <level.json> --json <out.json> [--full] [--binary <file.mtlvl>]` → exit 0/1/2; JSON: список `{code, severity, path, message, measured, limit}` (опц. `category`, `unit`, `fix_hint`) |
| `mtlvl_build` | Agent 05 | `bake-level` | `mtlvl_build --level <level.json> --out <out.mtlvl> --lightmap-dir <dir> [--release] [--strip-editor] [--no-detail-props] [--check-source]` → exit 0/1/2; при `RR_ERR_BUDGET` — exit 2 и файл не создан |
| `mtbake` | Agent 09 | `bake-lightmaps`, `bake-level` | `mtbake --scene <scene.mtbs> --out <dir> --quality fast\|normal\|high --bounce 0..2 --jobs N --report <bake_report.json>` → exit 0/1/2/3/4; пишет `lightmaps/lm_index.json`, `page_NNN.bin` |
| `mt_ref_render` (обёртка `rr_ref`) | Agent 05 | `preview --renderer ref` | `mt_ref_render --level <file.mtlvl> --camera <cam.json> --width W --height H --out <out.png>` → exit 0/3/4 |

Если бинарь не найден: `validate` без `--schema-only` → exit 3 (`MT-E-TOOL-MISSING`);
`preview --renderer auto` молча откатывается на `map`; `bake-level`/`bake-lightmaps` → exit 3.
Согласование с Agent 05: `mtlvl_build` либо принимает готовые страницы через `--lightmap-dir`
(рекомендуется), либо линкует `libmtbake.a` — байты страниц обязаны совпадать (golden-хеш).

## 3. Подкоманды

### 3.1 `validate`

Назначение: полная проверка уровня — V-01 (схема, свой валидатор подмножества Draft 2020-12) +
43 проверки `mtlvl_validate` (V-01…V-12, V-20…V-41, G1…G9).

| Аргумент | Тип | Обяз. | Описание |
|---|---|---|---|
| `LEVEL_JSON` | путь | да | исходник уровня (`format_version` 1.0) |
| `--report PATH` | путь / `-` | нет | куда писать `validation_report.json` (`-` = stdout) |
| `--format json\|text` | enum | нет | формат stdout-сводки (по умолчанию `text`; `--json` = полный отчёт) |
| `--schema-only` | флаг | нет | только V-01 своим валидатором, без C-валидатора |
| `--no-schema` | флаг | нет | пропустить V-01 (диагностика) |
| `--full` | флаг | нет | передать `--full` в `mtlvl_validate` (включая V-31/V-32, дольше) |
| `--binary PATH` | путь | нет | дополнительно проверить `.mtlvl` (`kind: level_binary`) |
| `--strict` | флаг | нет | warnings тоже дают exit 1 |
| `--max-warnings N` | int | нет | порог warnings (по умолчанию без порога) |

Входы: `level.json`; опционально `.mtlvl`. Выходы: `validation_report.json` (§6), stdout-сводка.
Коды: 0 — ошибок нет; 1 — есть ошибки-правила или `--strict` с warnings; 2 — есть бюджетные
ошибки (V-23…V-30, V-41); 3 — io/нет инструмента; 4 — internal.
Пример:
```
mtool validate levels/race_ring/level.json --report out/validation_report.json --strict
mtool validate levels/race_ring/level.json --schema-only --json
```

### 3.2 `gen-level`

Назначение: детерминированная генерация скелета/заготовки уровня по шаблону
(`race_ring`, `bando`, `freestyle_spot`, см. `ai_agent_workflow.md` §7) + описаний ассетов.

| Аргумент | Тип | Обяз. | Описание |
|---|---|---|---|
| `--template NAME` | enum | да | `race_ring`, `bando`, `freestyle_spot` |
| `--id ID` | `^[a-z0-9][a-z0-9_.-]{0,63}$` | да | `meta.id` и имя каталога `levels/<id>/` |
| `--seed N` | u32 | нет | мастер-сид; по умолчанию `xxh64(utf8(ID)) & 0xFFFFFFFF` |
| `--out PATH` | путь | нет | файл уровня; по умолчанию `levels/<id>/level.json` |
| `--params FILE` | JSON | нет | переопределения параметров шаблона (проверяются по списку ключей шаблона; неизвестный ключ → exit 1) |
| `--date YYYY-MM-DD` | дата | нет | `meta.created/modified`; по умолчанию константа `2026-12-15` (никакого `time()`) |
| `--emit-assets` / `--no-emit-assets` | флаг | нет | писать ли `levels/<id>/gen/*.mesh.gen.json`, `*.tex.gen.json`, `materials/*.mat.json` (по умолчанию да) |
| `--force` | флаг | нет | перезапись существующих файлов |
| `--report PATH` | путь | нет | `mt_gen_report-1.0` (список созданных файлов, seed, self-check G1–G7) |

Входы: встроенные шаблоны `tools/mtool/templates/*.json` + `--params`. Выходы: `level.json`,
`gen/*.gen.json`, `materials/*.mat.json`, отчёт. Перед записью выполняются self-check G1–G7
(как `tools/gen_level.py` Agent 05): проём ≥ 0.6 м, клиренс, `pass_direction`, дистанции 8…120 м,
поворот ≤ 90°, коридор без коллайдеров, ворота в границах. Нарушение → exit 1, файлы не пишутся.
Коды: 0 / 1 / 3 / 4.
```
mtool gen-level --template race_ring --id ridge_sprint --seed 1001 --out levels/ridge_sprint/level.json
```

### 3.3 `gen-mesh`

Назначение: процедурная генерация меша (LOD 0/1/2), UV0/UV1, vertex colors → `.mtmesh` + манифест.
Полное описание генераторов — `procedural_meshes.md`.

| Аргумент | Тип | Обяз. | Описание |
|---|---|---|---|
| `SPEC…` | пути | да* | один или несколько `*.mesh.gen.json` (`mt_meshgen-1.0`) |
| `--all` | флаг | да* | обработать все `*.mesh.gen.json` в `--gen-dir` (сортировка по имени) |
| `--gen-dir DIR` | путь | с `--all` | каталог gen-описаний |
| `--out PATH` | путь | нет | файл `.mtmesh` (один SPEC) или каталог; по умолчанию `assets/baked/meshes/<id>.mtmesh`, где `<id>` — `spec.id` |
| `--lods 0,1,2` | список | нет | какие LOD генерировать (отладка); по умолчанию из спеки |
| `--set key=value` | повтор | нет | переопределение `params.<key>` (dot-путь, значение — JSON или строка) |
| `--manifest PATH` | путь | нет | путь манифеста (по умолчанию `<out>.manifest.json`) |
| `--force` | флаг | нет | перезапись |

*— либо `SPEC…`, либо `--all`.
Выходы: `.mtmesh` v1 (header 64 Б, LOD-таблица, вершины 32 Б, индексы u16, трейлер xxHash64),
`*.manifest.json` (`mt_mesh_manifest-1.0`: спека, `spec_hash`, counts по LOD, AABB, вершины/грани
LOD, `lightmap.charts[]` с `uv1`-границами, хеши). Бюджет: `budget_tris_lod0` верхнего уровня спеки
(по умолчанию — по таблице генератора), `vertex_count ≤ 60 000`; превышение → exit 2, файлы не пишутся.
Коды: 0 / 1 / 2 / 3 / 4.
```
mtool gen-mesh examples/gen_gate.json --out assets/baked/meshes/levels/race_ring/gate_01.mtmesh
mtool gen-mesh --all --gen-dir levels/race_ring/gen --force
```

### 3.4 `gen-texture`

Назначение: генерация ретро-текстуры (PNG-источник + движковый блок `.mttex` с мипами и DXT1).
Полное описание — `procedural_textures.md`.

| Аргумент | Тип | Обяз. | Описание |
|---|---|---|---|
| `SPEC…` | пути | да* | `*.tex.gen.json` (`mt_texgen-1.0`) |
| `--all` | флаг | да* | все `*.tex.gen.json` в `--gen-dir` |
| `--gen-dir DIR` | путь | с `--all` | каталог gen-описаний |
| `--out DIR` | путь | нет | корень вывода (по умолчанию `assets/src/textures` для PNG и `assets/baked/textures` для `.mttex`; при `--out` оба под `DIR/src` и `DIR/baked`) |
| `--formats LIST` | список | нет | из `png,dxt1,rgb565,rgba8,r8`; по умолчанию из спеки (`png,dxt1`) |
| `--set key=value` | повтор | нет | переопределение `params.<key>` |
| `--force` | флаг | нет | перезапись |
| `--report PATH` | путь | нет | сводный манифест `mt_texture_manifest-1.0` |

Выходы: `<id>.png` (источник), `<id>.dxt1.mttex`, `<id>.rgb565.mttex` и т.д., манифест с
`psnr_db` (для DXT1/RGB565), размерами, `mip_count`, хешами. Ограничения: стороны 64…1024,
степень двойки (256/512 — основные; атлас 512/1024); иначе exit 1. Коды: 0 / 1 / 3 / 4.
```
mtool gen-texture examples/gen_texture_brick.json --out assets/baked/textures --formats png,dxt1,rgb565
```

### 3.5 `bake-lightmaps`

Назначение: запекание лайтмапов уровня в страницы 512² RGB565 через `mtbake`.

| Аргумент | Тип | Обяз. | Описание |
|---|---|---|---|
| `LEVEL_JSON` | путь | да | исходник уровня; меши `mesh://` ищутся в `assets/baked/meshes/<path>.mtmesh` |
| `--out DIR` | путь | да | каталог результата (создаётся `lightmaps/lm_index.json`, `lightmaps/page_NNN.bin`, `bake_report.json`) |
| `--quality fast\|normal\|high` | enum | нет | `meta.build.lightmap_quality` или `normal` |
| `--bounce 0\|1\|2` | int | нет | `world.lightmap.bounce` или 1 |
| `--jobs N` | int | нет | потоки `mtbake` (см. §1) |
| `--cache-dir DIR`, `--no-cache` | путь/флаг | нет | кэш по `lightmap_key`; `--no-cache` — пересчёт |
| `--report PATH` | путь | нет | по умолчанию `<out>/bake_report.json` |

Подготовка: `mtool` собирает `.mtbs` (трансформированные меши, материалы с albedo, чарты `uv1`,
солнце/небо/ambient из `world.*`, настройки `world.lightmap`, `source_hash` как master seed) в
кэше, затем вызывает `mtbake`. Коды: 0; 1 — нет мешей/битая спека; 2 — страниц > `max_pages`
(≤ 8) или превышен лимит люкселей; 3 — io/нет `mtbake`; 4 — internal.
```
mtool bake-lightmaps levels/race_ring/level.json --out out/race_ring --quality normal --jobs 4
```

### 3.6 `bake-level`

Назначение: сквозная сборка уровня одной командой (рекомендуется для агентов и CI).

| Аргумент | Тип | Обяз. | Описание |
|---|---|---|---|
| `LEVEL_JSON` | путь | да | исходник уровня |
| `--out PATH.mtlvl` | путь | да | итоговый `.mtlvl` (пишется атомарно; при ошибке не появляется) |
| `--release` | флаг | нет | бит 0 `build_flags` (`--release`) |
| `--strip-editor` | флаг | нет | бит 1 (`--strip-editor`, убрать `editor_hints`) |
| `--no-detail-props` | флаг | нет | бит 2 (`--no-detail-props`) |
| `--bake-quality fast\|normal\|high` | enum | нет | переопределяет `meta.build.lightmap_quality` |
| `--jobs N`, `--cache-dir DIR`, `--no-cache` | — | нет | как в `bake-lightmaps` |
| `--report-dir DIR` | путь | нет | куда положить `validation_report.json`, `bake_report.json`, `build_report.json` (по умолчанию рядом с `--out`) |
| `--preview PNG` | путь | нет | после успешной сборки сделать превью (`preview --renderer ref` или `map`) |
| `--preview-camera SPEC` | строка | нет | камера для превью (по умолчанию `preview_camera` из `meta` или `start`) |
| `--check-determinism` | флаг | нет | собрать дважды в два временных каталога и побайтово сравнить; расхождение → exit 4 |
| `--force` | флаг | нет | перезапись `--out` |

Порядок: (1) `validate` → exit 1/2 при ошибках; (2) актуализация ассетов: для каждого
`gen/*.mesh.gen.json`/`*.tex.gen.json` при отсутствии или устаревании выхода (сравнение
`spec_hash` из манифеста/реестра) вызывается `gen-mesh`/`gen-texture` (ошибка → 2/1/3);
(3) `bake-lightmaps` (кэш по `lightmap_key`); (4) `mtlvl_build` во временный файл; код 2 →
exit 2, `--out` не создаётся; (5) повторный `validate --binary`; (6) опционально `preview`;
(7) отчёты; (8) `os.replace` временного `.mtlvl` в `--out`. Коды: 0 / 1 / 2 / 3 / 4.
```
mtool bake-level levels/race_ring/level.json --out levels/race_ring/race_ring.mtlvl \
      --release --strip-editor --report-dir out/race_ring --preview out/race_ring/preview.png
```

### 3.7 `preview`

Назначение: детерминированное PNG-превью без GPU (карта) или через `rr_ref` (Agent 05).

| Аргумент | Тип | Обяз. | Описание |
|---|---|---|---|
| `SUBJECT` | путь | да | `level.json` или `.mtlvl` |
| `--out PNG` | путь | да | выходной PNG (без `tIME`/текстовых чанков) |
| `--renderer auto\|map\|ref` | enum | нет | `auto`: `ref`, если есть `.mtlvl` и `mt_ref_render`, иначе `map` |
| `--camera start\|preview\|<name>\|x,y,z,yaw,pitch[,fov]` | строка | нет | для `ref`/`persp`; `start` — первый race-спавн, `preview` — `meta.preview_camera`, `<name>` — `editor_hints.camera_bookmarks[].name` |
| `--mode map\|top\|persp\|wire` | enum | нет | для `map`: `map` (схема с легендой) / `top` (орто-карта высот); для `ref`: `persp`/`wire` |
| `--overlay LIST` | список | нет | `gates,corridors,colliders,spawn,nav,labels,grid` (по умолчанию `gates,corridors,colliders,spawn,labels,grid`) |
| `--width W`, `--height H` | int | нет | по умолчанию 640×360; для `map` допустимо 320…2560 |
| `--mtlvl PATH` | путь | нет | скомпилированный уровень для `ref`, если `SUBJECT` — JSON |
| `--report PATH` | путь | нет | `mt_output.json`: renderer, камера, хеш субъекта, размер PNG |

В `map`-режиме: цветовая шкала высот из heightmap/коллайдеров (если террейн — `terrain`-меш),
ворота — прямоугольник/окружность с номером чекпоинта и стрелкой `pass_direction`, коридор —
окружность `radius_m` + отрезки `approach_m`/`exit_m`, коллайдеры — контур AABB/проекция,
спавн — треугольник направления, границы мира — рамка; подписи — встроенный 5×7 ASCII-шрифт.
Коды: 0 / 1 (нечего рендерить, нет камеры) / 3 / 4.
```
mtool preview levels/race_ring/level.json --out out/race_ring_map.png --renderer map --width 960 --height 540
mtool preview levels/race_ring/race_ring.mtlvl --out out/race_ring_ref.png --renderer ref --camera preview
```

### 3.8 `registry`

Назначение: версионирование ассетов (хеши, происхождение, лицензии, lock-файл). Все записи
отсортированы по `asset_id`; дат/времени нет; запись атомарная; `registry_hash` = xxHash64
канонического JSON без поля `registry_hash`.

| Подкоманда | Аргументы | Действие | Коды |
|---|---|---|---|
| `init` | `[--path assets/registry.json] [--force]` | создать пустой `mt_registry-1.0` | 0/3 |
| `add` | `ASSET_ID --file PATH --kind mesh\|texture\|material\|level\|lightmap\|other --spec PATH --license CC0-1.0 [--format FMT] [--deps a,b] [--used-by PATH]… [--stats k=v]… [--update]` | вычислить `hash`/`file_hash`/`size_bytes`/`spec_hash`, вставить/обновить запись | 0/1/3 |
| `update` | `[--gen-dir DIR]… [--dry-run]` | пересчитать записи, у которых изменился `spec_hash` или входы `deps` (каскадно по DAG `deps`) | 0/1/3 |
| `verify` | `[--path REG] [--lock LOCK] [--check-license] [--check-orphans] [--report PATH]` | пересчитать хеши и сверить с реестром/локом; `--check-license`: allowlist `CC0-1.0`; `--check-orphans`: предупреждение о записях без `used_by` | 0/1/3 |
| `list` | `[--kind K] [--json]` | отсортированный список | 0/3 |
| `prune` | `--unused [--dry-run] [--yes]` | удалить записи без `used_by` (без `--yes` — только показать) | 0/1/3 |
| `lock` | `[--path REG] [--out assets.lock.json]` | записать `mt_registry_lock-1.0`: `{asset_id, path, hash, file_hash, size_bytes, license, deps}` | 0/3 |

Коды `verify`: 0 — всё совпало; 1 — расхождение хеша/лицензии/отсутствие в локе; 3 — файл из
реестра не найден на диске или ошибка чтения; 4 — internal.
```
mtool registry update --gen-dir levels/race_ring/gen
mtool registry verify --check-license --lock assets.lock.json --report out/registry_report.json
mtool registry lock --out assets.lock.json
```

### 3.9 `diff`

Назначение: семантический diff двух JSON-уровней или структурный diff двух `.mtlvl`.

| Аргумент | Тип | Обяз. | Описание |
|---|---|---|---|
| `A`, `B` | пути | да | сравниваемые файлы одного типа |
| `--kind auto\|level\|mtlvl\|mesh\|texture` | enum | нет | по умолчанию `auto` (по расширению/магии) |
| `--report PATH` | путь | нет | `mt_diff_report-1.0` (по умолчанию stdout) |
| `--check` | флаг | нет | exit 1 при наличии отличий, 0 если идентичны |
| `--ignore-dates` | флаг | нет | игнорировать `meta.created`, `meta.modified` |
| `--include-editor-hints` | флаг | нет | учитывать `editor_hints` (по умолчанию игнорируются) |
| `--include-stats` | флаг | нет | для `.mtlvl`/текстур добавить дельты метрик (`tri_count`, размеры секций, PSNR) |

JSON-режим: пути в нотации JSON Pointer (`/gates/2/inner_size/width_m`); массивы объектов
сопоставляются по `id` (или `index`, иначе позиционно); изменения: `added`, `removed`, `changed`
(`a`, `b`, `delta`, `delta_pct`). `.mtlvl`-режим: заголовок (`content_hash`, `source_hash`,
`level_id`, `tri_count`, `lightmap_count`, `mesh_count`, `texture_count`, `bounds`), таблица
секций (наличие, `count`, `size` по `tag`), без поэлементного diff мешей в v1.
Коды: 0 — отчёт сформирован (идентичны или отличия без `--check`); 1 — отличия при `--check`
или невалидный входной файл; 3 — io; 4 — internal.
```
mtool diff levels/race_ring/level.json out/race_ring/level.prev.json --check --ignore-dates
mtool diff out/a/race_ring.mtlvl out/b/race_ring.mtlvl --report out/diff.json
```

## 4. Конверт `--json`

```json
{
  "schema": "mt_envelope-1.0",
  "command": "validate",
  "exit_code": 0,
  "report_path": "out/validation_report.json",
  "report": { "schema": "mt_validation_report-1.0", "...": "..." }
}
```
При ошибке до формирования отчёта: `{"schema":"mt_error-1.0","command":"…","exit_code":3,"error":"MT-E-TOOL-MISSING","message":"…","context":{}}`.

## 5. Форматы входных описаний (ссылки)

| Формат | Файл | Версия | Где спецификация |
|---|---|---|---|
| Уровень | `level.json` | 1.0 | `../05_graphics_levels/level_schema.json` |
| Описание меша | `*.mesh.gen.json` | `mt_meshgen-1.0` | `procedural_meshes.md` §13 |
| Описание текстуры | `*.tex.gen.json` | `mt_texgen-1.0` | `procedural_textures.md` §11 |
| Описание материала | `*.mat.json` | `mt_matdef-1.0` | ниже |
| Манифест меша | `*.manifest.json` | `mt_mesh_manifest-1.0` | `procedural_meshes.md` §12 |
| Манифест текстуры | `*.manifest.json` | `mt_texture_manifest-1.0` | `procedural_textures.md` §10 |
| Реестр / лок | `registry.json` / `assets.lock.json` | `mt_registry-1.0` / `mt_registry_lock-1.0` | `report.md` §6 |
| Отчёт валидации | `validation_report.json` | `mt_validation_report-1.0` | §6 |
| Отчёт бейка | `bake_report.json` | `mt_bake_report-1.0` | §7 |
| Отчёт diff | `diff.json` | `mt_diff_report-1.0` | §8 |

`mt_matdef-1.0` (минимальный, `additionalProperties: false`):
`format_version: "1.0"`, `id` (`mat://…`), `diffuse` (`tex://…`), `detail` (`tex://…` | null),
`mat_class` (0…7), `flags` (подмножество `two_sided, unlit, emissive, alpha_test`), `tint`
(vec4), `uv_scale` (vec2), `emissive` (0…8), `alpha_ref` (0…1).

## 6. JSON-схема `validation_report.json` (`mt_validation_report-1.0`)

```json
{
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://multitool.dev/schemas/mt_validation_report-1.0.json",
  "type": "object",
  "additionalProperties": false,
  "required": ["schema", "format_version", "tool", "subject", "status", "summary", "budgets", "issues", "checks", "report_hash"],
  "properties": {
    "schema": { "const": "mt_validation_report-1.0" },
    "format_version": { "const": "1.0" },
    "tool": {
      "type": "object", "additionalProperties": false,
      "required": ["name", "version", "validator", "compiler"],
      "properties": {
        "name": { "const": "mtool" },
        "version": { "type": "string", "pattern": "^[0-9]+\\.[0-9]+\\.[0-9]+$" },
        "validator": { "type": ["string", "null"], "description": "версия mtlvl_validate; null при --schema-only" },
        "compiler": { "type": ["string", "null"], "description": "версия mtlvl_build; null если не вызывался" }
      }
    },
    "subject": {
      "type": "object", "additionalProperties": false,
      "required": ["kind", "path", "level_id", "source_hash", "canonical_bytes"],
      "properties": {
        "kind": { "enum": ["level_source", "level_binary"] },
        "path": { "type": "string", "description": "относительный POSIX-путь, не абсолютный" },
        "level_id": { "type": "string" },
        "source_hash": { "type": "string", "pattern": "^0x[0-9a-f]{16}$" },
        "binary_hash": { "type": ["string", "null"], "pattern": "^0x[0-9a-f]{16}$" },
        "canonical_bytes": { "type": "integer", "minimum": 0 }
      }
    },
    "status": { "enum": ["ok", "failed", "budget_exceeded", "skipped"] },
    "summary": {
      "type": "object", "additionalProperties": false,
      "required": ["total", "passed", "errors", "warnings", "skipped", "budget_errors"],
      "properties": {
        "total": { "const": 43 }, "passed": { "type": "integer", "minimum": 0, "maximum": 43 },
        "errors": { "type": "integer", "minimum": 0 }, "warnings": { "type": "integer", "minimum": 0 },
        "skipped": { "type": "integer", "minimum": 0 }, "budget_errors": { "type": "integer", "minimum": 0 }
      }
    },
    "budgets": {
      "type": "object", "additionalProperties": { "$ref": "#/$defs/budget" },
      "description": "ключи: triangles_level, triangles_frame, draw_calls, lightmap_pages, texture_bytes, geometry_bytes, max_mesh_vertices, dynamic_props, vram_bytes"
    },
    "issues": { "type": "array", "items": { "$ref": "#/$defs/issue" } },
    "checks": {
      "type": "array", "minItems": 43, "maxItems": 43, "items": { "$ref": "#/$defs/check" },
      "description": "по одной записи на код; порядок: V-01…V-12, V-20…V-41, G1…G9"
    },
    "report_hash": { "type": "string", "pattern": "^0x[0-9a-f]{16}$", "description": "xxHash64 канонического JSON без этого поля" }
  },
  "$defs": {
    "budget": {
      "type": "object", "additionalProperties": false,
      "required": ["measured", "limit", "unit", "status"],
      "properties": {
        "measured": { "type": "number" }, "limit": { "type": "number" },
        "unit": { "type": "string" }, "status": { "enum": ["ok", "warn", "exceeded"] }
      }
    },
    "issue": {
      "type": "object", "additionalProperties": false,
      "required": ["code", "severity", "category", "path", "message", "measured", "limit", "unit", "fix_hint"],
      "properties": {
        "code": { "type": "string", "pattern": "^(V-(0[1-9]|1[0-2]|2[0-9]|3[0-9]|4[01])|G[1-9])$" },
        "severity": { "enum": ["error", "warning"] },
        "category": { "enum": ["schema", "reference", "geometry", "gate", "race", "nav", "budget", "determinism", "encoding", "io"] },
        "path": { "type": "string", "pattern": "^/" },
        "message": { "type": "string" },
        "measured": { "type": ["number", "string", "null"] },
        "limit": { "type": ["number", "string", "null"] },
        "unit": { "type": ["string", "null"] },
        "fix_hint": { "type": "string" }
      }
    },
    "check": {
      "type": "object", "additionalProperties": false,
      "required": ["code", "status", "issues"],
      "properties": {
        "code": { "type": "string", "pattern": "^(V-(0[1-9]|1[0-2]|2[0-9]|3[0-9]|4[01])|G[1-9])$" },
        "status": { "enum": ["pass", "fail", "warn", "skip"] },
        "issues": { "type": "integer", "minimum": 0 },
        "note": { "type": "string" }
      }
    }
  }
}
```

Поля `issues[]`: первые шесть (`code, severity, path, message, measured, limit`) — формат
Agent 05; `category, unit, fix_hint` — аддитивное расширение Agent 09. Полный пример —
`examples/validation_report.example.json`.

## 7. JSON-схема `bake_report.json` (`mt_bake_report-1.0`)

```json
{
  "$schema": "https://json-schema.org/draft/2020-12/schema",
  "$id": "https://multitool.dev/schemas/mt_bake_report-1.0.json",
  "type": "object",
  "additionalProperties": false,
  "required": ["schema", "format_version", "tool", "subject", "settings", "pages", "surfaces", "patches", "stats", "status", "errors", "outputs", "pages_hash", "report_hash"],
  "properties": {
    "schema": { "const": "mt_bake_report-1.0" },
    "format_version": { "const": "1.0" },
    "tool": {
      "type": "object", "additionalProperties": false,
      "required": ["name", "version", "implementation"],
      "properties": {
        "name": { "const": "mtbake" },
        "version": { "type": "string", "pattern": "^[0-9]+\\.[0-9]+\\.[0-9]+$" },
        "implementation": { "const": "c11" }
      }
    },
    "subject": {
      "type": "object", "additionalProperties": false,
      "required": ["level_id", "source_hash", "input_hash", "lightmap_key"],
      "properties": {
        "level_id": { "type": "string" },
        "source_hash": { "type": "string", "pattern": "^0x[0-9a-f]{16}$" },
        "input_hash": { "type": "string", "pattern": "^0x[0-9a-f]{16}$", "description": "xxHash64 канонических bake-входов (меши+материалы+свет)" },
        "lightmap_key": { "type": "string", "pattern": "^0x[0-9a-f]{16}$", "description": "input_hash ^ версия mtbake; ключ кэша" }
      }
    },
    "settings": {
      "type": "object", "additionalProperties": false,
      "required": ["quality", "page_size", "format", "overbright_scale", "bounce", "luxels_per_meter_default", "samples_sun", "samples_ao", "samples_hero", "ao_radius_m", "patch_size_m", "dilate_texels", "jobs"],
      "properties": {
        "quality": { "enum": ["fast", "normal", "high"] },
        "page_size": { "enum": [256, 512, 1024, 2048] },
        "format": { "enum": ["rgb565", "dxt1", "rgba4444"] },
        "overbright_scale": { "type": "number", "minimum": 1.0, "maximum": 4.0 },
        "bounce": { "type": "integer", "minimum": 0, "maximum": 2 },
        "luxels_per_meter_default": { "type": "number", "minimum": 4, "maximum": 32 },
        "samples_sun": { "type": "integer" }, "samples_ao": { "type": "integer" }, "samples_hero": { "type": "integer" },
        "ao_radius_m": { "type": "number" }, "patch_size_m": { "type": "number" },
        "dilate_texels": { "const": 2 },
        "jobs": { "type": "integer", "minimum": 1, "maximum": 64, "description": "не влияет на байты; входит в отчёт как факт запуска" }
      }
    },
    "pages": {
      "type": "array", "minItems": 0, "maxItems": 8,
      "items": {
        "type": "object", "additionalProperties": false,
        "required": ["page_id", "width", "height", "format", "size_bytes", "rects", "utilization", "hash"],
        "properties": {
          "page_id": { "type": "integer", "minimum": 0 },
          "width": { "type": "integer" }, "height": { "type": "integer" },
          "format": { "const": "rgb565" }, "size_bytes": { "type": "integer", "minimum": 0 },
          "rects": { "type": "integer", "minimum": 0 }, "utilization": { "type": "number", "minimum": 0, "maximum": 1 },
          "hash": { "type": "string", "pattern": "^0x[0-9a-f]{16}$" }
        }
      }
    },
    "surfaces": {
      "type": "array",
      "items": {
        "type": "object", "additionalProperties": false,
        "required": ["surface_id", "mesh", "mode", "page_id", "rect_uv", "luxels_per_meter", "luxel_count"],
        "properties": {
          "surface_id": { "type": "integer", "minimum": 0 },
          "mesh": { "type": "string" }, "mode": { "enum": ["bake", "vertex", "flat"] },
          "page_id": { "type": ["integer", "null"], "description": "null для mode=vertex/flat" },
          "rect_uv": { "type": ["array", "null"], "items": { "type": "number" }, "minItems": 4, "maxItems": 4 },
          "luxels_per_meter": { "type": "number" }, "luxel_count": { "type": "integer", "minimum": 0 }
        }
      }
    },
    "patches": {
      "type": "object", "additionalProperties": false,
      "required": ["count", "sun_rays", "ao_rays", "bounce_patch_pairs", "bounce_hero_rays", "total_rays"],
      "properties": {
        "count": { "type": "integer", "minimum": 0 },
        "sun_rays": { "type": "integer", "minimum": 0 },
        "ao_rays": { "type": "integer", "minimum": 0 },
        "bounce_patch_pairs": { "type": "integer", "minimum": 0 },
        "bounce_hero_rays": { "type": "integer", "minimum": 0 },
        "total_rays": { "type": "integer", "minimum": 0 }
      }
    },
    "stats": {
      "type": "object", "additionalProperties": false,
      "required": ["luxels_total", "luxels_hero", "triangles_raycast", "bvh_nodes", "pages_used", "pages_limit"],
      "properties": {
        "luxels_total": { "type": "integer", "minimum": 0 }, "luxels_hero": { "type": "integer", "minimum": 0 },
        "triangles_raycast": { "type": "integer", "minimum": 0 }, "bvh_nodes": { "type": "integer", "minimum": 0 },
        "pages_used": { "type": "integer", "minimum": 0 }, "pages_limit": { "type": "integer", "minimum": 1 }
      }
    },
    "status": { "enum": ["ok", "budget_exceeded", "failed"] },
    "errors": {
      "type": "array",
      "items": {
        "type": "object", "additionalProperties": false,
        "required": ["code", "message"],
        "properties": { "code": { "type": "string" }, "message": { "type": "string" } }
      }
    },
    "outputs": {
      "type": "array",
      "items": {
        "type": "object", "additionalProperties": false,
        "required": ["path", "size_bytes", "hash"],
        "properties": { "path": { "type": "string" }, "size_bytes": { "type": "integer", "minimum": 0 }, "hash": { "type": "string", "pattern": "^0x[0-9a-f]{16}$" } }
      }
    },
    "pages_hash": { "type": "string", "pattern": "^0x[0-9a-f]{16}$" },
    "report_hash": { "type": "string", "pattern": "^0x[0-9a-f]{16}$" }
  }
}
```

Мини-пример (сокращённо):
```json
{
  "schema": "mt_bake_report-1.0", "format_version": "1.0",
  "tool": { "name": "mtbake", "version": "1.0.0", "implementation": "c11" },
  "subject": { "level_id": "ridge_loop", "source_hash": "0x5d1c0a7e9b3f2401", "input_hash": "0x27ab9c04e1d35f88", "lightmap_key": "0x27ab9c04e1d35f88" },
  "settings": { "quality": "normal", "page_size": 512, "format": "rgb565", "overbright_scale": 2.0, "bounce": 1,
                "luxels_per_meter_default": 8, "samples_sun": 16, "samples_ao": 32, "samples_hero": 64,
                "ao_radius_m": 2.0, "patch_size_m": 1.0, "dilate_texels": 2, "jobs": 4 },
  "pages": [ { "page_id": 0, "width": 512, "height": 512, "format": "rgb565", "size_bytes": 524288, "rects": 41, "utilization": 0.8125, "hash": "0x6b2f…" } ],
  "surfaces": [ { "surface_id": 3, "mesh": "mesh://levels/ridge_loop/meshes/warehouse_a", "mode": "bake", "page_id": 0,
                  "rect_uv": [0.0, 0.0, 0.375, 0.5], "luxels_per_meter": 8.0, "luxel_count": 32400 } ],
  "patches": { "count": 1984, "sun_rays": 4800000, "ao_rays": 9600000, "bounce_patch_pairs": 1967136, "bounce_hero_rays": 1920000, "total_rays": 18287136 },
  "stats": { "luxels_total": 300000, "luxels_hero": 30000, "triangles_raycast": 184000, "bvh_nodes": 327680, "pages_used": 2, "pages_limit": 8 },
  "status": "ok", "errors": [],
  "outputs": [ { "path": "lightmaps/page_000.bin", "size_bytes": 524288, "hash": "0x6b2f…" } ],
  "pages_hash": "0x9e04c1b7…", "report_hash": "0x…"
}
```

## 8. Отчёт `diff` (`mt_diff_report-1.0`, сокращённо)

```json
{
  "schema": "mt_diff_report-1.0", "format_version": "1.0",
  "tool": { "name": "mtool", "version": "1.0.0" },
  "subject": { "kind": "level", "a": { "path": "levels/race_ring/level.json", "hash": "0x…" },
               "b": { "path": "out/race_ring/level.prev.json", "hash": "0x…" } },
  "identical": false,
  "summary": { "added": 0, "removed": 1, "changed": 2 },
  "changes": [
    { "path": "/gates/3/inner_size/width_m", "kind": "changed", "a": 1.5, "b": 1.8, "delta": 0.3, "delta_pct": 20.0 },
    { "path": "/props/7", "kind": "removed", "a": { "id": "prop_sign_2" }, "b": null }
  ],
  "report_hash": "0x…"
}
```

## 9. Сводная таблица кодов возврата по подкомандам

| Подкоманда | 0 | 1 | 2 | 3 | 4 |
|---|---|---|---|---|---|
| `validate` | нет ошибок | ошибки правил/схемы, `--strict`+warnings | бюджетные ошибки | io/нет `mtlvl_validate` | internal |
| `gen-level` | создано | ошибка параметров/self-check G1–G7 | — | файл существует без `--force`, io | internal |
| `gen-mesh` | создано | битая спека/неизвестный генератор | бюджет меша/вершин | io | internal |
| `gen-texture` | создано | битая спека/размер не степень 2 | — | io | internal |
| `bake-lightmaps` | страницы готовы | нет мешей/битая спека | страниц > `max_pages` | io/нет `mtbake` | internal |
| `bake-level` | `.mtlvl` собран | ошибки валидации/сборки | `RR_ERR_BUDGET`/бюджет | io/нет инструмента | нарушен детерминизм/internal |
| `preview` | PNG готов | нечего рендерить | — | io/нет `mt_ref_render` при `--renderer ref` | internal |
| `registry` | ок | расхождение/лицензия | — | файл не найден/io | internal |
| `diff` | отчёт готов | `--check` и есть отличия; битый вход | — | io | internal |
