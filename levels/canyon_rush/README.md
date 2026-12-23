# Уровень `canyon_rush` — «Canyon Rush: Bolshoy Kanon»

Большое природное красное ущелье 320×320 м (`world.bounds = [-160,-4,-160]..[160,50,160]`),
режим `freestyle`, лицензия `CC0-1.0`, схема `level.json` 1.1, `geometry_mode = "grid"`
(ячейка 64 м). Кардинально отличается от `bando`/`bando_night` (промзона/двор) и
`race_ring` (плоский полигон с воротами): открытый ландшафт с пологим террейном
(`amp = 14` м, максимум ≈11.7 м, медиана ≈4.4 м), петлёй каньона по 27 точкам и
4 широкими открытыми чашами для облёта препятствий.

## Наполнение

- террейн-меш `terrain` 128×128 ячеек (32 768 треугольников), `uv1` пологий;
  коридор и 4 чаши выровнены flatten-дисками по `PATH` (радиус 16 м, у старта 20 м;
  чаши радиусом 24–26 м) на y≈0;
- 7 каменных арок `arch_1..arch_7` (`arch_portal`) в створе коридора;
- 28 скал-шпилей `spire_tall/spire_mid/spire_low` (`silo`, каменный тинт):
  4 группы по 5 шпилей в чашах + 8 столбов-слаломов вдоль коридора;
  у каждого шпиля свой box-коллайдер (`col_spire_*`);
- 6 каменных трамплинов `ramp_rock` (`ramp`, 6×10×2.5 м) на коридоре;
- 8 больших колец-ориентиров `hoop_5` (`gate`, 5×5 м) на пути, привязаны к
  узлам `track` (`kind: gate`, `prop`);
- 14 флагов на столбах (dynamic) у арок, 16 деревьев, 10 кустов,
  16 групп валунов, 16 пучков травы;
- `gates: []`, `checkpoints: []`, `race: {}`; справочный слой `track` —
  `canyon_big_loop` (`kind: loop`, `closed: true`, 27 узлов);
- 33 коллайдера: пол, 4 периметральные стены, 28 шпилей.

## Состав

- `level.json` — исходник уровня (схема `tools/schemas/level_schema_1_1.json`).
- `gen/*.tex.gen.json` — 8 спек текстур (`mtool gen-texture`): `terrain_atlas`,
  `detail_noise`, `concrete_raw`, `foliage_atlas`, `flag_cloth_red`, `weeds`,
  `wood_planks`, `metal_painted`.
- `gen/*.mesh.gen.json` — 20 спек мешей (`mtool gen-mesh`): `terrain`, `start_pad`,
  `arch_1..7`, `spire_tall/spire_mid/spire_low`, `ramp_rock`, `hoop_5`, `flag`,
  `pole_4m`, `tree`, `bush`, `rubble`, `weeds`.
- `canyon_rush.mtlvl` — финальный скомпилированный уровень (2 347 480 Б,
  34 180 три, 20 мешей, 8 текстур, 9 SURF, 128 PROP, 33 COLL, 1 страница
  лайтмапа 512² RGB565).
- `golden.json` — `content_hash 0x2ccf79f33f867c53`,
  `source_hash 0x3a7988797bf3bcd6`, `mtlvl_sha256`, `lightmap_pages_hash`
  `0xd8f78e777e0ad448`, `lm_index_sha256`, `page_000_sha256`.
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

Террейн и арки — `variant: vertexlit` + `lightmap.mode: vertex`; bake-поверхность
одна — `sg_start_pad` 24×24 у старта (реальный `mtbake`, 1 страница 512² RGB565).

## Проверка

```powershell
python tests/tooling/test_level_fast.py --mtool tools/mtool.py `
       --mtbake build/mtbake.exe --level-dir levels/canyon_rush `
       --workdir "$env:TEMP\test_canyon_rush"
```

Локально: `mtool validate --asset-dir` — exit 0, 0 ошибок (только warning `V-37`);
`test_level_fast.py` — `checks=45 fails=0`; `mtool preview --renderer map/ref` — OK.
Террейн `vertexlit` — асимметричный `uv1` heightfield не проходит planar-affine
chart для bake; ассеты/лайтмапы/`golden.json` пересобраны детерминированно.
