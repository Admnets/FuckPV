# assets/props — каталог переиспользуемых пропов (T-064)

Каталог наполнен реальными процедурными пропами для MVP-уровней `race_ring` и `bando`
по формату `docs/current_research/01_levels_common/report.md` §14 и
`docs/adr/ADR-029-stage3-levels-schema-props-materials-bounds.md`:

```text
assets/props/
  catalog.json                              mt_props_catalog-1.0 (сортировка по id, catalog_hash)
  shared/
    gates/<id>/
      prop.json                             mt_prop-1.0
      <id>.mtmesh                           mtmesh v1 (LOD0..LOD2)
      gate_frame.mttex                      mttex v1 (DXT1/RGBA8, мипы)
      gen/<id>.mesh.gen.json                mt_meshgen-1.0 (исходник)
      gen/<tex>.tex.gen.json                mt_texgen-1.0 (исходник)
    obstacles/<id>/...
    props/<id>/...
```

Все ассеты — собственная процедурная генерация (`tools/mtgen`), лицензия `CC0-1.0`.
Хеши — xxHash64 seed 0 (`manifest_hash`, `catalog_hash`, `content_hash`, `file_hash`),
временных меток и абсолютных путей нет.

## Состав (16 пропов)

| Префаб (`prefab://…`) | Тип | Назначение |
|---|---|---|
| `shared/gates/gate_square_2m` | gate | квадратные ворота 2×2 м со стойками (`race_ring`) |
| `shared/gates/gate_arch_4m` | gate | арочные ворота 4×2.8 м (`race_ring`) |
| `shared/gates/gate_hex_2m` | gate | шестиугольные ворота 2.2×2.2 м (`race_ring`) |
| `shared/gates/gate_hoop_2m` | gate | кольцо 2.4 м (`race_ring`, `bando`) |
| `shared/obstacles/container_20ft` | container | контейнер 20 футов 6.06×2.59×2.44 м (`race_ring`, `bando`) |
| `shared/obstacles/barrel` | obstacle | бочка 0.9 м (`bando`) |
| `shared/obstacles/cone` | obstacle | конус 0.6 м (`bando`) |
| `shared/obstacles/barrier` | obstacle | барьер 1.5 м (`race_ring`, `bando`) |
| `shared/obstacles/crate` | obstacle | ящик 1 м (`bando`) |
| `shared/obstacles/pallet` | obstacle | паллета 1.2×0.8 м (`bando`) |
| `shared/props/flag` | flag | динамический флаг 1.2×0.8 м (`race_ring`, `bando`) |
| `shared/props/banner` | flag | баннер 2.0×0.5 м (`bando`) |
| `shared/props/light_pole` | obstacle | фонарный столб 9 м (`bando`) |
| `shared/props/pole_3m` | marker | маркерная стойка 3 м (`race_ring`) |
| `shared/props/tree` | vegetation | дерево (`race_ring`) |
| `shared/props/bush` | vegetation | куст (`race_ring`) |

Уровни `levels/race_ring` и `levels/bando` намеренно не изменены и остаются на inline
`props[]`; перевод уровней на `prefab://` — отдельная задача.

## Использование

Ссылка из `level.json` (формат 1.1):

```json
{
  "id": "pr_gate_00",
  "prefab": "prefab://shared/gates/gate_square_2m",
  "transform": {"position": [0.0, 2.5, 20.0], "rotation": [0, 0, 0, 1]},
  "static": true,
  "shadow": "blob"
}
```

Резолвер `tools/props_catalog.py` разворачивает `prefab://` в `mesh`/`material`/`collider`
до `validate`/`compile`:

```bash
python tools/mtool.py validate levels/<id>/level.json --props-dir assets/props
python tools/mtool.py compile  levels/<id>/level.json -o out.mtlvl \
    --props-dir assets/props --asset-dir assets/props --force
```

## Перегенерация

Каталог детерминированно пересобирается из `gen/*.gen.json` (исходники и бинарники
перегенерируются через `mtool gen-texture`/`gen-mesh`):

```bash
python tools/props_catalog_build.py --out assets/props --force
```

Два прогона в чистые каталоги байт-в-байт идентичны; тест `props_catalog_test`
(`tests/tooling/test_props_catalog.py`) проверяет индексацию, файлы/хеши, детерминизм ×2,
резолв `prefab://`, `validate`/`compile` и соответствие закоммиченного каталога сборке.
