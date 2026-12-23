# Уровень `canyon_rush` — «Canyon Rush: Bolshoy Kanon»

Большое природное красное ущелье 320×320 м (`world.bounds = [-160,-4,-160]..[160,50,160]`),
режим `freestyle`, лицензия `CC0-1.0`, схема `level.json` 1.1, `geometry_mode = "grid"`
(ячейка 64 м). Открытый пологий ландшафт (`amp = 14` м, максимум ≈11.7 м, медиана ≈4.4 м)
с петлёй каньона по 27 точкам и 4 широкими чашами для облёта препятствий.

## Наполнение

- террейн-меш `terrain` 128×128 ячеек (32 768 треугольников); коридор и 4 чаши
  выровнены flatten-дисками по `PATH` (радиус 16 м, у старта 20 м; чаши 24–26 м)
  на y≈0. Текстура террейна — бесшовный `canyon_ground` 512² (`type: ground`),
  без 2×2 атласа (устранён шахматный артефакт);
- **7 каменных арок** `arch_1..arch_7` (`arch_portal`) в створе коридора;
- **28 скал-шпилей** `spire_tall/spire_mid/spire_low` (`silo`, каменный тинт):
  4 группы по 5 шпилей в чашах + 8 столбов-слаломов вдоль коридора,
  у каждого свой box-коллайдер `col_spire_*`;
- **22 разноцветных ворот разных форм**: 8 больших колец `hoop_5` на петле
  (привязаны к `track`-узлам), 10 новых ворот `gate_square_4`, `gate_hex_4`,
  `gate_arch_6`, `gate_hoop_3` вдоль маршрута и 4 у чаш;
- **6 каменных трамплинов** `ramp_rock` (6×10×2.5 м);
- **4 руины-постройки**: `ruin_tower` ×2 (5×5×9), `ruin_hut` (8×6×4, двускатная
  крыша), `ruin_store` (6×4×3) — у каждой box-коллайдер `col_ruin_*`;
- **3 строительные вышки** `scaffold_tower` (4×4×8, 3 настила);
- **6 грузовых контейнеров** `container_20ft` (в т.ч. штабель из двух);
- **лагерь/склад**: 6 ящиков, 6 бочек, 3 поддона, 5 конусов, 4 барьера,
  2 генератора, 1 трейлер, 4 фонарных столба;
- **6 деревянных платформ**, **3 загона-изгороди**, **8 баннеров** (включая
  стартовый `banner_start`);
- **растительность**: 16 деревьев, 10 кустов + 8 `tree_tall`, 6 `tree_wide`,
  6 `bush_big`, 16 групп валунов, 16 пучков травы;
- 14 флагов на столбах (dynamic), 37 коллайдеров (пол, 4 стены, 28 шпилей, 4 руины);
- `gates: []`, `checkpoints: []`, `race: {}`; справочный слой `track` —
  `canyon_big_loop` (`kind: loop`, `closed: true`, 27 узлов).

## Текстуры

Все 15 текстур пересобраны: квадратные — **512×512** (dxt1/r8/rgba8),
`banner_start` — 512×128 (соотношение 4:1 сохранено); объём `texture_bytes`
= 4 194 584 Б. Террейн использует бесшовный `canyon_ground` 512² вместо
атласа `terrain_atlas`.

## Состав

- `level.json` — исходник уровня (схема `tools/schemas/level_schema_1_1.json`).
- `gen/*.tex.gen.json` — 15 спек текстур (`mtool gen-texture`).
- `gen/*.mesh.gen.json` — 44 спеки мешей (`mtool gen-mesh`).
- `canyon_rush.mtlvl` — финальный скомпилированный уровень:
  **5 772 552 Б**, **36 532 три**, **44 меша**, **15 текстур (512²)**,
  **9 SURF**, **223 PROP** (14 dynamic), **37 COLL**, 1 страница лайтмапа 512² RGB565.
- `golden.json` — `content_hash 0xe07bf545ec1fe812`,
  `source_hash 0xead5c1fc38421282`,
  `mtlvl_sha256 e50c0c71cc15d1234171d647500eadbf436dc828a4e38b8dc760dafd44a9a8b3`,
  `lightmap_pages_hash 0xd8f78e777e0ad448`.

## Сборка и проверка

```powershell
$assets = "$env:TEMP\canyon_rush_assets"; $bake = "$env:TEMP\canyon_rush_bake"; $out = "$env:TEMP\canyon_rush_out"
python tools/mtool.py gen-texture levels/canyon_rush/gen/*.tex.gen.json --asset-dir $assets --force
python tools/mtool.py gen-mesh    levels/canyon_rush/gen/*.mesh.gen.json --asset-dir $assets --force
python tools/mtool.py validate    levels/canyon_rush/level.json --asset-dir $assets --json
python tools/mtool.py bake-lightmaps --level levels/canyon_rush/level.json --asset-dir $assets --out $bake --mtbake build/mtbake.exe
python tools/mtool.py compile levels/canyon_rush/level.json -o $out/canyon_rush.mtlvl --asset-dir $assets --lightmap-dir $bake --force
python tools/mtool.py check-source levels/canyon_rush/level.json $out/canyon_rush.mtlvl
Copy-Item $out/canyon_rush.mtlvl levels/canyon_rush/canyon_rush.mtlvl -Force
python tests/tooling/test_level_fast.py --mtool tools/mtool.py --mtbake build/mtbake.exe --level-dir levels/canyon_rush --workdir "$env:TEMP\test_canyon_rush"
```

Локально: `validate --asset-dir` — exit 0, 0 ошибок (только warning `V-37`);
`test_level_fast.py` — `checks=52 fails=0`; оценка draw calls — 226 (лимит 250).
Террейн `vertexlit` (асфальтовый атлас не использовался из-за planar-affine chart
для bake); bake-поверхность одна — `sg_start_pad` 24×24 у старта.
