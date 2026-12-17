# Уровень 2 `bando` — «Цех 9»

Заброшенная промзона 160×120×46 м (`world.bounds = [-80,-2,-60]..[80,44,60]`),
режим `freestyle`, лицензия `CC0-1.0`, схема `level.json` 1.1, `geometry_mode = "grid"`
(ячейка 24 м). 7 зон: двор, ангары A/B с проёмами и люком, каркас с лесами, контейнерный
лабиринт (24 контейнера), силос + эстакада труб, арка-портал, башенный кран, периметр.
Элементы трассы — только `props[]` (44 маркера: 4 кольца/арки, 6 флагов dynamic,
6 баннеров, 12 стрелок-декалей, 16 конусов/барьеров), `gates: []`, `checkpoints: []`,
`race: {}`; `track` не используется. `detail_props.enabled = false`.

## Состав

- `level.json` — исходник уровня (схема `tools/schemas/level_schema_1_1.json`).
- `gen/*.tex.gen.json` — 17 спек текстур (`mtool gen-texture`, `tex://shared/*.mttex`).
- `gen/*.mesh.gen.json` — 59 спек мешей (`mtool gen-mesh`, `mesh://levels/bando/*.mtmesh`).
  Статика уровня — в world-координатах (identity `transform`, D-35); размещение задаётся
  полем спеки `placement` (`position_m`, `yaw_deg`), добавленным в `mtool gen-mesh`
  (T-044; обратно совместимо).
- `bando.mtlvl` — финальный скомпилированный уровень (коммитится).
- `golden.json` — `content_hash`, `source_hash`, SHA-256 `.mtlvl`, бюджеты и счётчики секций.
- `.mtmesh`/`.mttex`/лайтмапы в репозиторий не коммитятся — пересобираются детерминированно.

## Сборка (во временный каталог)

Из корня репозитория (Python 3.11+, собранный `mtbake` из `build/`):

```powershell
$assets = "$env:TEMP\bando_assets"
$out    = "$env:TEMP\bando_out"
python tools/mtool.py gen-texture levels/bando/gen/*.tex.gen.json --asset-dir $assets --force
python tools/mtool.py gen-mesh    levels/bando/gen/*.mesh.gen.json --asset-dir $assets --force
python tools/mtool.py validate levels/bando/level.json --asset-dir $assets --json
python tools/mtool.py bake-level --level levels/bando/level.json --asset-dir $assets `
       --out $out --mtbake build/mtbake.exe --force
python tools/mtool.py info $out/bando.mtlvl --json
python tools/mtool.py check-source levels/bando/level.json $out/bando.mtlvl
Copy-Item $out/bando.mtlvl levels/bando/bando.mtlvl -Force
```

Либо пошагово: `mtool bake-lightmaps --level levels/bando/level.json --asset-dir $assets
--out $out --mtbake build/mtbake.exe`, затем `mtool compile levels/bando/level.json
-o levels/bando/bando.mtlvl --asset-dir $assets --lightmap-dir $out --force`.

Ожидаемые бюджеты: `tris = 11842` (≤150k), `SURF + PROP = 44 + 67 = 111` видимых
объектов (≤150–200), `textures = 17` / `texture_bytes = 1 966 392` (≤64 МиБ),
`lightmap = 1` страница 512² RGB565 (≤6), `.mtlvl` ≈ 3,37 МБ.
Статика мира — 44 `SURF` (вкл. 24 контейнера и 6 флагштоков); флаги — 6 динамических `PROP`.
`mtool validate --asset-dir` — 0 ошибок (только предупреждения `V-37` о пропуске
mesh-коллайдеров и `V-32` о недоступности декодера `.mtlvl → JSON`).

## Проверка

```powershell
python tests/tooling/test_level_bando.py --mtool tools/mtool.py `
       --mtbake build/mtbake.exe --c-checker build/test_render_retro_level.exe `
       --level-dir levels/bando --workdir "$env:TEMP\test_level_bando"
python tools/mtool.py preview levels/bando/bando.mtlvl --out "$env:TEMP\bando_map.png" `
       --renderer map --force
```

CTest: `level_bando_test` (регистрируется в `CMakeLists.txt` при наличии цели `mtbake`).
Тест проверяет схему/JSON, валидацию с ассетами (0 ошибок), V-09 и проёмы, детерминизм ×2
(генерация → bake → compile в два временных каталога → побайтово равен коммитируемому
`.mtlvl` и `golden.json`), бюджеты по `info --json`, привязки `MATL`/`SURF`/`LMPI`,
`check-source`, C-загрузчик и smoke `mtool preview --renderer map`.
