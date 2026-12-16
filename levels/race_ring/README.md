# Уровень `race_ring` (Stage 3, T-040)

Компактная открытая арена 160×160 м (`world.bounds` 192×192×54 м) с визуальной
гоночной петлёй из 6 ворот-пропов, 10 флагами (6 динамических + 4 статических),
2 хардлами, ангаром, контейнером-башней, 4 мачтами света и декором за стенами.
Режим `freestyle`, без гонки/таймера: `gates=[]`, `checkpoints=[]`, `race={}`.
Справочный слой `track` (`race_ring_loop`, G0→G1→G2→G3→G4→G5→G0) в `.mtlvl` v1
не компилируется. Границы — `world.out_of_bounds` + невидимые стены/потолок в
`colliders[]`; у ворот полные коллайдеры рамы/стоек с проёмом.

## Состав

- `level.json` — схема 1.1 (`tools/schemas/level_schema_1_1.json`), лицензия `CC0-1.0`.
- `gen/*.tex.gen.json` — 16 спецификаций `mt_texgen-1.0` (`terrain_atlas`, `asphalt_worn`,
  `concrete_wall`, `corrugated_metal`, `metal_painted`, `metal_galvanized`, `wood_planks`,
  `hazard_stripes`, `checker_start`, `flag_cloth_red`, `banner_start`, `sign_ring`,
  `gate_numbers_atlas`, `chevron_arrow`, `foliage_atlas`, `detail_noise`).
- `gen/*.mesh.gen.json` — 22 спецификации `mt_meshgen-1.0` (террейн, стартовая плита,
  5 воротных мешей, флаг, столбы, контейнер, ангар, квады/панели, дерево, куст).
- `race_ring.mtlvl` — финальный детерминированный бинарник (`.mtlvl` v1, 16 секций,
  `LMPI`/`LMPD`, `MATL.diffuse_tex/detail_tex` заполнены).
- `golden.json` — golden-хеши `.mtlvl`, лайтмапов и всех `.mtmesh`/`.mttex`.
- `tests/tooling/test_level_race_ring.py` (ctest `level_race_ring_test`).

`.mtmesh`/`.mttex`/лайтмапы не коммитятся — пересобираются командами ниже.

## Сборка (из корня репозитория)

```powershell
$W = "build/race_ring"       # ASCII-путь; на Windows без кириллицы
$MTBAKE = "build/win/mtbake.exe"   # собранный из CMake (target mtbake)

python tools/mtool.py gen-texture levels/race_ring/gen/*.tex.gen.json `
    --asset-dir "$W/assets" --report "$W/textures_manifest.json" --force
python tools/mtool.py gen-mesh levels/race_ring/gen/*.mesh.gen.json `
    --asset-dir "$W/assets" --report "$W/meshes_manifest.json" --force

python tools/mtool.py bake-lightmaps --level levels/race_ring/level.json `
    --asset-dir "$W/assets" --props-dir "$W/props" --out "$W/bake" --mtbake $MTBAKE

python tools/mtool.py validate levels/race_ring/level.json `
    --asset-dir "$W/assets" --props-dir "$W/props" --json
python tools/mtool.py compile levels/race_ring/level.json `
    -o "$W/race_ring.mtlvl" --asset-dir "$W/assets" --props-dir "$W/props" `
    --lightmap-dir "$W/bake" --force
python tools/mtool.py check-source levels/race_ring/level.json "$W/race_ring.mtlvl"
python tools/mtool.py info "$W/race_ring.mtlvl" --json
python tools/mtool.py preview levels/race_ring/level.json `
    --out "$W/race_ring_map.png" --renderer map
```

Альтернатива одной командой: `python tools/mtool.py bake-level --level
levels/race_ring/level.json --asset-dir "$W/assets" --props-dir "$W/props"
--out "$W/baked" --mtbake $MTBAKE`.

Тест: `ctest --test-dir build/win -R level_race_ring_test --output-on-failure`
(два полных прогона генерации→bake→compile, побайтовое сравнение с
`levels/race_ring/race_ring.mtlvl` и `golden.json`).

## Фактические бюджеты (golden.json)

- треугольники LOD0 (уникальные меши): **5 776** (лимит ≤150k error; цель 50–100k
  не достигается — оценка 10–12k принята PO, искусственно не добиваем);
- видимые объекты: **77** (`SURF` 2 + `PROP` 75: 6 динамических + 69 статических),
  конвенция ≤150–200; `V-25` без merge = 77 DC (лимит 250);
- текстуры: 16 `.mttex`, `TEXD` **3 102 312 Б** (DXT1/RGBA8/R8 с мипами, ≤64 МБ);
- лайтмапы: **1** страница 512² RGB565 (`LMPD` 524 288 Б, ≤8 страниц);
- геометрия: `MESD` 190 800 Б; `.mtlvl`: 3 838 472 Б, `content_hash=0x0ff81a9e6fd400cc`,
  `source_hash=0xd8405dad2886210c`;
- `detail_props.enabled=false`, `merge_static_props=false`, `audio_emitters=[]`,
  `nav` отсутствует, `wind_volumes=[]`.

## Валидатор: предупреждения (0 errors)

- `V-37` — проверка дубликатов mesh-геометрии по `.mtmesh` не выполняется в JSON-
  валидаторе; по world-вершинам проверены все 43 box-коллайдера, доля дублей <5 %.
- `F-03` ×6 — advisory: прямая цилиндрическая проверка соседних узлов `track`
  (радиус = половина проёма, узлы в центрах проёмов) касается полных коллайдеров
  рамы ворот. Сам проём свободен: проверено сэмплированием объёма проёма и V-09.
- `V-32` — декодер `.mtlvl → JSON` не входит в MVP (отложен PO, пост-MVP).

## Отклонения от отчёта 02 / учёт D-35

- D-35: `static_geometry` в world-space с identity transform — `sg_terrain`
  (192×192 м, 48×48, `lightmap.mode=bake`, 2.5 люкселя/м) и `sg_start_pad`
  (24×24, `flat`) сгенерированы `terrain` в мировых координатах. Стартовая
  шахматка вынесена в проп `pr_start_checker` (квад с поворотом yaw 59,42°), т.к.
  генератор `quad` не имеет origin/поворота.
- Из-за D-35 (один планарный chart на bake-поверхность) ангар и контейнер —
  пропы, не bake-поверхности; реально запекается только террейн → **1 страница**
  лайтмапа (ориентир 2 страницы включал ангар, что несовместимо с одним
  планарным chart; лимит ≤8 соблюдён).
- `world.grid.pvs_mode="none"` вместо `heightfield`: статика в world-space имеет
  единый якорь `SURF` в ячейке (0,0,0); heightfield-PVS мог бы отсечь террейн из
  части ячеек. Сетка 6×6 (`GRID` 36 ячеек) сохранена, `PVSD` не пишется.
- Коллайдеры ворот: **33** box (≈34 по отчёту). У арки G0 нижняя балка рамы лежит
  на/ниже земли y=0; её коллайдер опущен, чтобы не пересекать `col_ground` (V-09)
  и не перекрывать проём. Остальные: 5×(4 сегмента рамы + 2 стойки) + 3 (G0).
- Ворота G3 (башня) используют отдельный меш `gate_square_2_tower` (стойки 0,6 м),
  G1/G5 — `gate_square_2` (стойки 1,1 м): длина стоек запекается в меш генератором.
- 4 статических флага расставлены у G1, G3, G5 и ангара (в `layout_plan.json` их
  координаты не заданы); координаты/кватернионы ворот, спавнов, коллайдеров,
  узлов `track` и `world.out_of_bounds` совпадают с `layout_plan.json`.
