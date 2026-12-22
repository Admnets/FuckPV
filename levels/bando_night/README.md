# Уровень 3 `bando_night` — «Заброшка №2: Цех 10»

Вторая заброшенная промзона (вечерний вариант «Цеха 9»): те же 160×120×46 м
(`world.bounds = [-80,-2,-60]..[80,44,60]`), но со сдвинутой на закат
атмосферой — тёплый горизонт, низкое солнце, плотноватый туман, холодный ambient.
Режим `freestyle`, лицензия `CC0-1.0`, схема `level.json` 1.1.

## Состав

- `level.json` — исходник уровня (схема `tools/schemas/level_schema_1_1.json`).
- `gen/*.tex.gen.json` — 17 спек текстур.
- `gen/*.mesh.gen.json` — 59 спек мешей (`mesh://levels/bando_night/*.mtmesh`).
- `bando_night.mtlvl` — скомпилированный уровень (собран с `--synthetic-lightmaps`,
  1 страница 256² RGB565, 131 072 Б).
- `golden.json` — хеши и бюджеты.

## Отличия от `bando`

- Новый id/нейм: `bando_night`, «Bando Night: Zabroshka N2 (Abandoned Yard 2)».
- Небо/свет: зенит `[0.12,0.15,0.28]`, горизонт `[0.85,0.52,0.34]`,
  солнце `[-0.42,0.26,0.87]` (нормировано) интенсивность 1.6,
  туман `[0.72,0.55,0.45]` 45–210 м, ambient `[0.18,0.19,0.26]`.
- Меши/материалы переименованы в `levels/bando_night/…` и `mat://bando_night/…`.
  Геометрия, пропы и коллайдеры те же (44 SURF, 67 PROP, 204 COLL).

## Сборка (Windows, python 3.12)

```powershell
$py = "python"   # 3.11+
python tools/mtool.py gen-texture levels/bando_night/gen/*.tex.gen.json --asset-dir $assets --force
python tools/mtool.py gen-mesh    levels/bando_night/gen/*.mesh.gen.json --asset-dir $assets --force
python tools/mtool.py validate levels/bando_night/level.json --asset-dir $assets --json
python tools/mtool.py compile levels/bando_night/level.json -o $out/bando_night.mtlvl --asset-dir $assets --synthetic-lightmaps --force
python tools/mtool.py info $out/bando_night.mtlvl --json
python tools/mtool.py check-source levels/bando_night/level.json $out/bando_night.mtlvl
```

Проверено локально: validate — 0 ошибок (только warning V-37), compile OK
(2 973 832 Б, content_hash `0xc1df5a97a6cc9765`, source_hash `0x0f5606d7cc5a3a72`),
check-source OK.
