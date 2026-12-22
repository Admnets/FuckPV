# Уровень 3 `bando2` — «Заброшка №2: Цех 10»

Вторая заброшенная промзона (вечерний вариант «Цеха 9»): те же 160×120×46 м
(`world.bounds = [-80,-2,-60]..[80,44,60]`), но со сдвинутой на закат
атмосферой — тёплый горизонт, низкое солнце, плотноватый туман, холодный ambient.
Режим `freestyle`, лицензия `CC0-1.0`, схема `level.json` 1.1.

## Состав

- `level.json` — исходник уровня (схема `tools/schemas/level_schema_1_1.json`).
- `gen/*.tex.gen.json` — 17 спек текстур.
- `gen/*.mesh.gen.json` — 59 спек мешей (`mesh://levels/bando2/*.mtmesh`).
- `bando2.mtlvl` — скомпилированный уровень (собран с `--synthetic-lightmaps`,
  1 страница 256² RGB565, 131 072 Б).
- `golden.json` — хеши и бюджеты.

## Отличия от `bando`

- Новый id/нейм: `bando2`, «Bando 2: Zabroshka N2 (Abandoned Yard 2)».
- Небо/свет: зенит `[0.12,0.15,0.28]`, горизонт `[0.85,0.52,0.34]`,
  солнце `[-0.42,0.26,0.87]` (нормировано) интенсивность 1.6,
  туман `[0.72,0.55,0.45]` 45–210 м, ambient `[0.18,0.19,0.26]`.
- Меши/материалы переименованы в `levels/bando2/…` и `mat://bando2/…`.
  Геометрия, пропы и коллайдеры те же (44 SURF, 67 PROP, 204 COLL).

## Сборка (Windows, python 3.12)

```powershell
$py = "python"   # 3.11+
python tools/mtool.py gen-texture levels/bando2/gen/*.tex.gen.json --asset-dir $assets --force
python tools/mtool.py gen-mesh    levels/bando2/gen/*.mesh.gen.json --asset-dir $assets --force
python tools/mtool.py validate levels/bando2/level.json --asset-dir $assets --json
python tools/mtool.py compile levels/bando2/level.json -o $out/bando2.mtlvl --asset-dir $assets --synthetic-lightmaps --force
python tools/mtool.py info $out/bando2.mtlvl --json
python tools/mtool.py check-source levels/bando2/level.json $out/bando2.mtlvl
```

Проверено локально: validate — 0 ошибок (только warning V-37), compile OK
(2 972 728 Б, content_hash `0x626969fa01e1f7c3`, source_hash `0x602153d929eb8156`),
check-source OK.
