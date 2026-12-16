# Проверки и воспроизводимость — 01_levels_common

Дата: 2026-12-16. Все команды — read-only/во временном каталоге `%TEMP%\gigatool\leveltest`;
исходники репозитория не изменялись (кроме папки исследования и строки README).

## 1. Состояние ветки и инструментов

```text
git log --oneline -3
4661cc1 docs(status): launch three level research streams with PO clarifications
dc541a9 docs(status): plan levels research and Stage 3 level tasks
58b1eb7 docs(status): accept T-034 golden/SSIM, T-035 perf, T-037 render parity

python tools/mtool.py --help
usage: mtool [-h] [--version] COMMAND ...
  COMMAND
    preview   deterministic PNG level preview (no GPU)

python tools/mtlvl_build.py --help
mtlvl_build 1.2.0 — deterministic .mtlvl toolchain
  {validate,compile,info,check-source}
```

Вывод: `mtool.py` 1.0.0 содержит только `preview`; `validate/compile/info/check-source`
находятся в `tools/mtlvl_build.py` 1.2.0.

## 2. Валидация и сборка текущей фикстуры

```text
python tools/mtlvl_build.py validate tests/fixtures/mtlvl/example_level.json
validate: OK (0 errors, 21 warnings)
```

Предупреждения: trimesh-пропуски (V-05…V-10, V-11, V-12, V-20, V-37, V-39), V-20 warning
`segment checkpoint 2->3 intersects collider 'col_warehouse_02' at t=0.55`, бюджетные
warning-пропуски V-23/V-24/V-26/V-27/V-28/V-29/V-41, V-32 (нет декодера `.mtlvl→JSON`).
0 ошибок.

```text
python tools/mtlvl_build.py compile tests/fixtures/mtlvl/example_level.json -o ex.mtlvl --force
compile: OK ex.mtlvl size=15816 content_hash=0x7a2a3b5f73850db7 source_hash=0xe60c85054bfe1557
```

`info --json`: version 1, header_size 128, flags 15, section_count 17, mesh_count 16,
texture_count 0, lightmap_count 0, tri_count 0, geometry_bytes 0, texture_bytes 0,
lightmap_bytes 0.

## 3. Минимальный freestyle-уровень без ворот (временный файл)

Состав: `meta.mode="freestyle"`, `race:{}`, одна `static_geometry` без ассетов,
`spawn_points` kind freestyle, `col_ground`, `gates`/`checkpoints` отсутствуют.

```text
python tools/mtlvl_build.py validate free.json --json   → 0 errors, warnings (asset checks)
python tools/mtlvl_build.py compile free.json -o free.mtlvl --force
compile: OK free.mtlvl size=1624 content_hash=0xb58f7b4fd1460583 source_hash=0x290ba4599995db20
```

Вывод: свободный полёт без `gates[]`/`checkpoints[]`/`race`-механики валидируется и
компилируется в `.mtlvl` v1 уже сейчас (warning'и — из-за отсутствия ассетов и V-32).

## 4. Негативные проверки расширяемости

```text
# добавлено корневое поле "track": {"id":"t","route":[]}
V-01 error $.track: additional property 'track' is not allowed
exit=-1 (non-zero)

# добавлены gates[] без checkpoints[] в freestyle-уровне
V-03 error $.gates[0].checkpoint: checkpoint 0 does not exist in checkpoints[]
```

Вывод: текущий `level_schema.json` 1.0 (Draft 2020-12, `additionalProperties:false`)
отклоняет `track`; `gates[]` в free-flight требует `checkpoints[]` и тянет race-семантику.
Для 1.1 нужна новая схема (вне read-only `research/`) и расширение валидатора.

## 5. Наблюдения по коду (строки)

- `tools/mtlvl_schema.py:111-112` — `default_schema_path()` указывает на
  `research/05_graphics_levels/level_schema.json` (архив read-only; новую схему нужно
  хранить вне `research/` и передавать через `--schema` или обновить default в T-038/39).
- `tools/mtlvl_build.py:1378-1379` — `MATL.diffuse_tex = 0xFFFFFFFF`,
  `detail_tex = 0xFFFFFFFF` всегда.
- `tools/mtlvl_build.py:1565-1566` — `SURF.first_index = 0`, `index_count = 0` всегда.
- `tools/mtlvl_build.py:1094` — `_parse_mttex` принимает форматы `0,1,2,7`
  (RGBA8, RGB565, DXT1, R8); DXT5/ETC1/ETC1+ALPHA/ASTC отклоняются.
- `tools/mtlvl_build.py:1496` — `BUDGET_LIGHTMAPS = 16`, `--synthetic-lightmaps` создаёт
  по одной странице 256×256 RGB565 на каждую bake-поверхность.
- `tests/fixtures/rr_ref/make_synthetic.py:7-9, 212-217` — тестовая фикстура патчит
  `MATL.diffuse_tex` и `SURF.index_count` после компилятора и пересчитывает хеши.
- `src/render/rr_core.c:3165-3239, 3291-3297, 3518-3636` — каждый `SURF`/`PROP`
  даёт отдельный `draw_elements`/`draw_arrays`; `batches` группируют state, но
  `draw_calls` считает каждый элемент; `frame_same_batch` не объединяет разные меши.
- `src/render/rr_core.c` (frame build) не обходит `GATE`/`CKPT`/`TRIG` как визуальную
  геометрию: рисуются только `SURF` и `PROP`.
- `docs/handoff/render_retro.md` §T-030 (строки 947-951): в `MESD` экспортируется
  только LOD0 `.mtmesh`; LOD-цепочка `MESI.lod_next` — для разных `.mtmesh` в
  `static_geometry.lod.meshes`.
- `tests/tooling/test_mtbake.py` — единственное место, где строятся `.mtbs` v1 (тестовый
  хелпер); продуктивного `mtool bake-lightmaps`/сборщика `.mtbs` нет.

## 6. Git (после работы)

Смотри финальный ответ и `git log` ветки: ветка `research/01-levels-common` от
`4661cc1`, коммиты docs-only; `research/`, `src/`, `include/`, `tools/`, `tests/`,
`docs/*` не изменялись.
