# Уровень `canyon_rush` — «Canyon Rush: Krasnyy Kanon»

Природное красное ущелье 200×200 м (`world.bounds = [-100,-4,-100]..[100,50,100]`),
режим `freestyle`, лицензия `CC0-1.0`, схема `level.json` 1.1, `geometry_mode = "grid"`
(ячейка 40 м). В отличие от `bando`/`bando_night` (промзона/двор с ангарами, контейнерами,
силосами и краном) и `race_ring` (петля ворот на плоском полигоне) это **открытый
природный ландшафт**: террейн-меш `terrain` (96×96 ячеек, 18 432 треугольника) с
извилистым каньоном, вдоль которого «прорезан» коридор (flatten-диски по ломаной
`PATH` из 12 точек, пол на y≈0), 4 каменные арки `arch_portal` в створе коридора
(static_geometry, world-координаты), флаги на столбах у арок (8 флагов dynamic +
8 столбов), деревья/кусты на склонах, валуны и трава по краям. `gates: []`,
`checkpoints: []`, `race: {}`; справочный слой `track` — `canyon_corridor`
(kind `corridor`, 12 узлов-вейпоинтов вдоль коридора, в `.mtlvl` не компилируется).

## Состав

- `level.json` — исходник уровня (схема `tools/schemas/level_schema_1_1.json`).
- `gen/*.tex.gen.json` — 7 спек текстур (`mtool gen-texture`): `terrain_atlas`,
  `detail_noise`, `concrete_raw`, `foliage_atlas`, `flag_cloth_red`, `weeds`, `wood_planks`.
- `gen/*.mesh.gen.json` — 12 спек мешей (`mtool gen-mesh`): `terrain` (96×96),
  `start_pad` (20×20, bake-поверхность у старта), `arch_1..arch_4`, `flag`, `pole_4m`,
  `tree`, `bush`, `rubble`, `weeds`.
- `canyon_rush.mtlvl` — финальный скомпилированный уровень (коммитится, с реальным
  запечённым лайтмапом 512² RGB565, 1 страница).
- `golden.json` — `content_hash`, `source_hash`, SHA-256 `.mtlvl`, лайтмапов и бюджетов.
- `.mtmesh`/`.mttex`/`.mtbs`/лайтмапы в репозиторий не коммитятся — пересобираются
  детерминированно.

## Сборка (во временный каталог)

```powershell
$assets = "$env:TEMP\canyon_rush_assets"
$bake   = "$env:TEMP\canyon_rush_bake"
$out    = "$env:TEMP\canyon_rush_out"
python tools/mtool.py gen-texture levels/canyon_rush/gen/*.tex.gen.json --asset-dir $assets --force
python tools/mtool.py gen-mesh    levels/canyon_rush/gen/*.mesh.gen.json --asset-dir $assets --force
python tools/mtool.py validate    levels/canyon_rush/level.json --asset-dir $assets --json
python tools/mtool.py bake-lightmaps --level levels/canyon_rush/level.json --asset-dir $assets `
       --out $bake --mtbake build/mtbake.exe
python tools/mtool.py compile levels/canyon_rush/level.json -o $out/canyon_rush.mtlvl `
       --asset-dir $assets --lightmap-dir $bake --force
python tools/mtool.py info $out/canyon_rush.mtlvl --json
python tools/mtool.py check-source levels/canyon_rush/level.json $out/canyon_rush.mtlvl
Copy-Item $out/canyon_rush.mtlvl levels/canyon_rush/canyon_rush.mtlvl -Force
```

Террейн и арки — `variant: vertexlit` + `lightmap.mode: vertex` (вершинное освещение);
bake-поверхность одна — `sg_start_pad` (асимметричный `uv1` у террейна не проходит
условие planar-affine chart для bake). Реальный `mtbake` сохранён в
`golden.json`: `lightmap_pages_hash`, `lm_index_sha256`, `page_000_sha256`.

Ожидаемые бюджеты: `tri = 19 002` (≤150k, в целевом диапазоне 50k–100k не дотягивает —
низкий контур допустим), `mesh = 12`, `tex = 7`, `texture_bytes = 917 624`,
`geometry_bytes = 455 048`, `lightmap = 1` страница 512², `SURF = 6` (террейн,
стартовая плита, 4 арки), `PROP = 68` (8 dynamic: флаги), `COLL = 5` (пол + 4
периметральные стены), `.mtlvl` ≈ 1,91 МБ. `mtool validate --asset-dir` — 0 ошибок
(только предупреждение `V-37` о пропуске mesh-коллайдеров).

## Проверка

```powershell
python tests/tooling/test_level_fast.py --mtool tools/mtool.py `
       --mtbake build/mtbake.exe --level-dir levels/canyon_rush `
       --workdir "$env:TEMP\test_canyon_rush"
python tools/mtool.py preview levels/canyon_rush/canyon_rush.mtlvl `
       --out "$env:TEMP\canyon_rush_map.png" --renderer map --force
python tools/mtool.py preview levels/canyon_rush/canyon_rush.mtlvl --renderer ref `
       --ref-renderer build/mt_ref_render.exe --out "$env:TEMP\canyon_overview.png" `
       --camera "-96,40,72,53.13,-15.82,95" --width 1280 --height 720 --force
```

На локальной машине (без полного CMake-дерева) `test_level_fast.py` прогнан с
`mtbake.exe`, собранным из `tools/mtbake/*.c` собранным clang: `checks=44 fails=0`.
