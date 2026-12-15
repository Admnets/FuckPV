# .mtlvl — бинарный формат скомпилированного уровня

Версия документа: 1.0 (2026-12-14). Версия формата: `RR_LEVEL_VERSION = 1`.
Все числа — **little-endian**. `u8/u16/u32/u64` — беззнаковые целые, `f32` — IEEE-754 binary32.
Все структуры упакованы (`#pragma pack(1)` + `static_assert` на `sizeof` и на каждый `offsetof`),
неявного паддинга нет. Строки — UTF-8 с завершающим NUL, выровнены на 4 байта.

Файл читается целиком (`fetch` → `ArrayBuffer` в WASM, `mt_fs_read_all` на десктопе) и
разбирается без аллокаций в горячем пути: все указатели — смещения внутрь одного буфера.

---

## 1. Общая раскладка

```
+--------------------------------------------------+ 0
| header (128 B)                                   |
+--------------------------------------------------+ 128
| section table (32 B * section_count)             |
+--------------------------------------------------+ 128 + 32*N
| padding до 16                                    |
+--------------------------------------------------+ data_start
| section 0 (16-aligned)                           |
| section 1 ...                                    |
+--------------------------------------------------+ file_size - 8
| file hash (u64, xxHash64 от [0, file_size-8))    |
+--------------------------------------------------+ file_size
```

Инварианты:

* `data_start = align16(128 + 32*section_count)`;
* секции идут по возрастанию `offset`, не пересекаются, каждая начинается на 16-байтной границе;
* байты выравнивающего паддинга — нули (входят в хеш файла);
* секции сортируются по `tag`, затем по `index` — порядок детерминирован и не зависит от
  порядка обхода хеш-таблиц в компиляторе (R4);
* внутри `MESD`/`TEXD`/`LMPD` каждый элемент выровнен на 16 байт.

Порядок секций в файле выбран под стриминг: метаданные → материалы → геометрия → свет →
геймплей. Загрузчик может отдать GPU первые три группы до того, как дочитает остальное.

| Порядок | TAG | Назначение |
|---:|---|---|
| 1 | `INFO` | имя, описание, параметры гонки, смещения в `STRT` |
| 2 | `STRT` | строковая таблица |
| 3 | `MATL` | материалы (64 B каждый) |
| 4 | `MESI` | индекс мешей (64 B) |
| 5 | `MESD` | вершины + индексы |
| 6 | `TEXI` | индекс текстур (40 B) |
| 7 | `TEXD` | сжатые пиксели (мип-цепочки) |
| 8 | `LMPI` | индекс страниц лайтмапов (32 B) |
| 9 | `LMPD` | страницы лайтмапов |
| 10 | `SURF` | батчи мира (48 B) |
| 11 | `BSPL` | узлы BSP (32 B) |
| 12 | `LEAF` | листья BSP + PVS-ссылки (48 B) |
| 13 | `PVSD` | RLE-битсеты видимости |
| 14 | `GRID` | ячейки открытого мира |
| 15 | `PROP` | инстансы пропов (80 B) |
| 16 | `OCTR` | октодерево пропов (24 B) |
| 17 | `GATE` | ворота (96 B) |
| 18 | `CKPT` | чекпоинты (64 B) |
| 19 | `SPWN` | точки спавна (64 B) |
| 20 | `TRIG` | триггеры (80 B) |
| 21 | `COLL` | коллайдеры: заголовки + плоскости + вершины |
| 22 | `CBVH` | BVH коллайдеров (32 B на узел) |
| 23 | `AUDI` | аудио-эмиттеры (64 B) |
| 24 | `NAVG` | навигационный граф |

Максимум 32 секции; на практике 24. Секция с `count = 0` может отсутствовать.

---

## 2. Заголовок (128 байт)

| Offset | Type | Поле | Значение / правило |
|---:|---|---|---|
| 0 | `char[8]` | `magic` | `4D 54 4C 56 4C 00 00 00` = `"MTLVL\0\0\0"` |
| 8 | `u32` | `version` | `1`. Несовпадение → `RR_ERR_FORMAT` |
| 12 | `u32` | `header_size` | `128` |
| 16 | `u32` | `flags` | бит 0: little-endian (`1` обязательно); бит 1: есть `NAVG`; бит 2: есть `GRID`; бит 3: есть `PVSD`; биты 4–31: 0 |
| 20 | `u32` | `section_count` | 1…32 |
| 24 | `u64` | `file_size` | полный размер файла, обязан совпасть с переданным |
| 32 | `u64` | `content_hash` | xxHash64 по `[data_start, file_size-8)` |
| 40 | `u64` | `source_hash` | xxHash64 канонизированного JSON-источника (для CI-гейта «исходник ↔ бинарь») |
| 48 | `u32` | `build_tool_version` | `0x0001_0000` = 1.0 |
| 52 | `u32` | `build_flags` | бит 0: `--release`, бит 1: `--strip-editor`, бит 2: `--no-detail-props` |
| 56 | `f32[3]` | `bounds_min` | AABB мира, метры |
| 68 | `f32[3]` | `bounds_max` | AABB мира, метры |
| 80 | `u32` | `level_id` | xxHash32 от `meta.id` в UTF-8 |
| 84 | `u32` | `lightmap_count` | число страниц |
| 88 | `u32` | `mesh_count` | число мешей |
| 92 | `u32` | `texture_count` | число текстур |
| 96 | `u32` | `tri_count` | суммарно треугольников в уровне (бюджет ≤ 400 000) |
| 100 | `u32` | `section_table_offset` | `128` (фиксировано, для будущей расширяемости) |
| 104 | `u8[16]` | `uuid` | детерминированный: xxHash3-128 от канонического JSON. **Не** случайный |
| 120 | `u64` | `header_hash` | xxHash64 по `[0,120)` |

```
00000000  4d 54 4c 56 4c 00 00 00  01 00 00 00  80 00 00 00  |MTLVL...........|
00000010  0f 00 00 00  18 00 00 00  a0 8f 2c 00  00 00 00 00  |..........,.....|
```
(пример: версия 1, header_size 128, flags 0x0F, 24 секции, файл 2 916 256 байт)

---

## 3. Таблица секций (32 байта на запись)

| Offset | Type | Поле | Значение |
|---:|---|---|---|
| 0 | `u32` | `tag` | fourCC, ASCII в порядке следования байт: `'INFO'` = `49 4E 46 4F` |
| 4 | `u32` | `index` | под-индекс; `0` для уникальных секций |
| 8 | `u64` | `offset` | абсолютное смещение от начала файла, 16-aligned |
| 16 | `u64` | `size` | размер в байтах |
| 24 | `u32` | `count` | число элементов |
| 28 | `u32` | `elem_size` | размер элемента; `0` — переменный (строки, блобы) |

Проверка при загрузке: `elem_size != 0 ⇒ size == count * elem_size` (иначе `RR_ERR_FORMAT`).

FourCC-теги — ровно 4 символа, пробелов внутри нет (в отличие от IFF/RIFF, чтобы не
зависеть от регистра при сравнении через `memcmp`).

---

## 4. Секции

### 4.1 `INFO` — 160 байт, `count = 1`

| Offset | Type | Поле |
|---:|---|---|
| 0 | `u32` | `name_off` (смещение в `STRT`) |
| 4 | `u32` | `desc_off` |
| 8 | `u32` | `author_off` |
| 12 | `u32` | `mode` (0 race, 1 freestyle, 2 training) |
| 16 | `u32` | `difficulty` (1…5) |
| 20 | `u32` | `drone_class` (0 5inch_open, 1 5inch_spec, 2 5inch_freestyle, 3 3inch, 4 whoop) |
| 24 | `u32` | `laps` |
| 28 | `f32` | `time_limit_s` |
| 32 | `f32` | `countdown_s` |
| 36 | `u32` | `spawn_default` (индекс в `SPWN`) |
| 40 | `u32` | `spawn_freestyle` |
| 44 | `f32` | `fog_start_m` |
| 48 | `f32` | `fog_end_m` |
| 52 | `f32` | `fog_density` |
| 56 | `f32[3]` | `fog_color` |
| 68 | `f32[3]` | `ambient_color` |
| 80 | `f32` | `ambient_intensity` |
| 84 | `f32[3]` | `sun_dir` |
| 96 | `f32[3]` | `sun_color` |
| 108 | `f32` | `sun_intensity` |
| 112 | `u32` | `gate_count` |
| 116 | `u32` | `checkpoint_count` |
| 120 | `u32` | `trigger_count` |
| 124 | `u32` | `race_flags` (бит 0 require_order, бит 1 respawn_last_cp, бит 2 no_laps) |
| 128 | `u32` | `sky_kind` (0 gradient, 1 cubemap) |
| 132 | `f32[3]` | `zenith_color` |
| 144 | `f32[3]` | `horizon_color` |
| 156 | `f32` | `cloud_coverage` (0…1) |

Небо одно на уровень, поэтому живёт в `INFO`, а не в отдельной секции: 32 байта против
32 байт заголовка секции + запись в таблице. Кубмап неба, если он есть, — обычная текстура
в `TEXI`, ссылка через `sky_kind = 1` и `MATL[0].diffuse_tex`.

### 4.2 `STRT` — строковая таблица

```
u32 total_size;  // включает сам заголовок, 4-aligned
u8  bytes[total_size - 4];
```
Строки разделены `\0`. Смещения в `INFO`/`GATE`/`TRIG` указывают на начало строки.
Дубликаты не схлопываются (детерминизм важнее 2 КБ экономии).

### 4.3 `MATL` — материал, 64 байта

| Offset | Type | Поле |
|---:|---|---|
| 0 | `u32` | `material_id` |
| 4 | `u32` | `mat_class` (0…7, см. `rr_material_class`) |
| 8 | `u32` | `diffuse_tex` (индекс в `TEXI`, `0xFFFFFFFF` = none) |
| 12 | `u32` | `detail_tex` |
| 16 | `u32` | `flags` (1 two_sided, 2 unlit, 4 emissive, 8 alpha_test, 16 additive, 32 decal) |
| 20 | `f32` | `alpha_ref` |
| 24 | `f32[4]` | `tint` |
| 40 | `f32` | `emissive` |
| 44 | `f32[2]` | `uv_scale` |
| 52 | `f32[2]` | `uv_offset` |
| 60 | `u32` | `program_hash` (FNV-1a64 от набора define, младшие 32 бита) |

### 4.4 `MESI` — индекс меша, 64 байта

| Offset | Type | Поле |
|---:|---|---|
| 0 | `u32` | `mesh_id` |
| 4 | `u32` | `vertex_format` (0 world, 1 prop, 2 sprite) |
| 8 | `u32` | `vertex_count` (≤ 60 000) |
| 12 | `u32` | `index_count` (кратно 3) |
| 16 | `u64` | `vertex_offset` (в `MESD`) |
| 24 | `u64` | `index_offset` (в `MESD`) |
| 32 | `f32[3]` | `aabb_min` |
| 44 | `f32[3]` | `aabb_max` |
| 56 | `u32` | `lod_next` (`0xFFFFFFFF` = нет) |
| 60 | `f32` | `lod_distance_m` |

### 4.5 `MESD` — данные мешей

Последовательно, каждый блок выровнен на 16:
`vertices[vertex_count]` в формате `RR_VF_*` (32/32/20 байт), затем `indices[count]` как `u16`.
Индексы — локальные для меша. Треугольники хранятся как `(i0,i1,i2)` по часовой стрелке
при взгляде снаружи (CCW в GL-системе, Y-up, −Z forward).

### 4.6 `TEXI` — индекс текстуры, 40 байт

| Offset | Type | Поле |
|---:|---|---|
| 0 | `u32` | `tex_id` |
| 4 | `u32` | `format` (0 rgba8, 1 rgb565, 2 dxt1, 3 dxt5, 4 etc1, 5 etc1+alpha, 6 astc4x4, 7 r8) |
| 8 | `u32` | `width` |
| 12 | `u32` | `height` |
| 16 | `u32` | `mip_count` (1 = без мипов) |
| 20 | `u32` | `flags` (см. `RR_TEX_*`) |
| 24 | `u64` | `data_offset` (в `TEXD`) |
| 32 | `u32` | `data_size` |
| 36 | `u32` | `reserved` |

Мипы идут подряд, размер каждого вычисляется из `width/height/format` (для блочных форматов —
`max(1, w/4) * max(1, h/4) * block_bytes`), отдельной таблицы нет. Это должно совпадать
с формулой загрузчика; тест `test_mip_offsets` сверяет сумму с `data_size`.

### 4.7 `LMPI` — страница лайтмапа, 32 байта

| Offset | Type | Поле |
|---:|---|---|
| 0 | `u32` | `page_id` |
| 4 | `u32` | `width` (256/512/1024/2048) |
| 8 | `u32` | `height` |
| 12 | `u32` | `format` (0 rgb565, 1 dxt1, 2 rgba4444) |
| 16 | `u64` | `data_offset` (в `LMPD`) |
| 24 | `u32` | `data_size` |
| 28 | `u32` | `overbright_scale_q8` (2.0 → 512) |

### 4.8 `SURF` — батч мира, 48 байт

| Offset | Type | Поле |
|---:|---|---|
| 0 | `u32` | `surface_id` |
| 4 | `u32` | `mesh_id` |
| 8 | `u16` | `material_id` |
| 10 | `u16` | `lightmap_page` (`0xFFFF` = нет) |
| 12 | `f32[4]` | `lightmap_rect` (u0, v0, u1, v1 в UV страницы) |
| 28 | `u32` | `first_index` |
| 32 | `u32` | `index_count` |
| 36 | `u32` | `flags` (1 detail, 2 sky, 4 unlit, 8 decal) |
| 40 | `u32` | `leaf_index` (`0xFFFFFFFF` для открытого мира) |
| 44 | `u32` | `batch_group` (сортировочный ключ, назначен компилятором) |

Один `SURF` = один draw call в идеале; `batch_group` задаёт порядок внутри прохода.

### 4.9 `BSPL` — узел BSP, 32 байта

| Offset | Type | Поле |
|---:|---|---|
| 0 | `f32[4]` | `plane` (nx, ny, nz, d), нормаль единичная |
| 16 | `i32` | `front` (индекс узла или `-1`) |
| 20 | `i32` | `back` |
| 24 | `u32` | `leaf_index` (`0xFFFFFFFF`, если это узел) |
| 28 | `u32` | `reserved` |

### 4.10 `LEAF` — лист BSP, 48 байт

| Offset | Type | Поле |
|---:|---|---|
| 0 | `u32` | `first_surface` |
| 4 | `u32` | `surface_count` |
| 8 | `f32[3]` | `mins` |
| 20 | `f32[3]` | `maxs` |
| 32 | `u32` | `pvs_offset` (в `PVSD`) |
| 36 | `u32` | `pvs_size` |
| 40 | `u32` | `cluster_id` |
| 44 | `u32` | `flags` (1 outdoor, 2 portal, 4 sky) |

### 4.11 `PVSD` — потенциально видимые множества

Если `leaf.pvs_size == 0` — лист видит всё (открытая сцена, PVS не строился).
Иначе это RLE: пары `(u8 run_len, u8 bits)`, `run_len` в 1…255, каждая пара разворачивается
в `run_len` байт. Развёрнутый размер = `ceil(leaf_count / 8)` байт на лист.
Проверка: сумма `run_len` == `ceil(leaf_count/8)`, иначе `RR_ERR_FORMAT`.

### 4.12 `GRID` — открытый мир

Заголовок (32 байта): `f32 origin_x`, `f32 origin_z`, `u32 dim_x`, `u32 dim_z`,
`f32 cell_size_m`, `u32 cell_count`, `u64 reserved`.
Далее `cell_count` записей по 16 байт:

| Offset | Type | Поле |
|---:|---|---|
| 0 | `i16` | `cx` |
| 2 | `i16` | `cz` |
| 4 | `u32` | `first_surf` |
| 8 | `u32` | `surf_count` |
| 12 | `u32` | `vis_offset` (в `PVSD`, 0 = видит всё) |

### 4.13 `PROP` — инстанс, 80 байт

| Offset | Type | Поле |
|---:|---|---|
| 0 | `u32` | `prop_id` |
| 4 | `u32` | `mesh_id` |
| 8 | `u16` | `material_id` |
| 10 | `u8` | `flags` (1 static, 2 blob_shadow, 4 animated, 8 lod) |
| 11 | `u8` | `anim_kind` (0 none, 1 flag, 2 rotor, 3 sway, 4 blink) |
| 12 | `f32[3]` | `position` |
| 24 | `f32[4]` | `rotation` |
| 40 | `f32[3]` | `scale` |
| 52 | `f32` | `anim_amplitude` |
| 56 | `f32` | `anim_frequency_hz` |
| 60 | `u32` | `collider_id` (`0xFFFFFFFF` = нет) |
| 64 | `f32[3]` | `collider_half` |
| 76 | `u32` | `batch_group` |

### 4.14 `OCTR` — узел октодерева, 24 байта

| Offset | Type | Поле |
|---:|---|---|
| 0 | `f32[3]` | `center` |
| 12 | `f32` | `half_extent` |
| 16 | `u32` | `first_prop` |
| 20 | `u16` | `prop_count` |
| 22 | `u8` | `child_mask` (биты 0…7 — октанты) |
| 23 | `u8` | `depth` |

Дети хранятся подряд, если установлены биты `child_mask` (в порядке возрастания октанта).
Максимум 8 уровней; при 8 объектах на лист дальнейшее дробление прекращается.

### 4.15 `GATE` — ворота, 96 байт

| Offset | Type | Поле |
|---:|---|---|
| 0 | `u32` | `gate_id` |
| 4 | `u32` | `kind` (0 race, 1 freestyle, 2 start_finish) |
| 8 | `f32[3]` | `position` (центр проёма) |
| 20 | `f32[4]` | `rotation` |
| 36 | `f32[2]` | `inner_size` (w, h) |
| 44 | `f32[3]` | `pass_direction` |
| 56 | `f32` | `corridor_radius` |
| 60 | `f32` | `approach_m` |
| 64 | `f32` | `exit_m` |
| 68 | `u32` | `checkpoint_index` |
| 72 | `u32` | `style_flags` (1 arrow, 2 banner, 3 pulse, 4 chase) |
| 76 | `f32[3]` | `light_color` |
| 88 | `u32` | `banner_tex` |
| 92 | `u32` | `number` |

### 4.16 `CKPT` — чекпоинт, 64 байта

| Offset | Type | Поле |
|---:|---|---|
| 0 | `u32` | `index` |
| 4 | `u32` | `gate_id` (`0xFFFFFFFF` для waypoint) |
| 8 | `f32[3]` | `position` |
| 20 | `f32[4]` | `rotation` |
| 36 | `f32` | `radius_m` |
| 40 | `f32[3]` | `direction` |
| 52 | `f32` | `angle_tolerance_deg` |
| 56 | `u32` | `kind` (0 gate, 1 waypoint) |
| 60 | `u32` | `reserved` |

### 4.17 `SPWN` — точка спавна, 64 байта

| Offset | Type | Поле |
|---:|---|---|
| 0 | `u32` | `spawn_id` |
| 4 | `u32` | `kind` (0 race, 1 freestyle, 2 respawn) |
| 8 | `f32[3]` | `position` |
| 20 | `f32[4]` | `rotation` |
| 36 | `u32` | `drone_class` |
| 40 | `f32` | `altitude_agl_m` |
| 44 | `u32` | `flags` |
| 48 | `u32[4]` | `reserved` |

### 4.18 `TRIG` — триггер, 80 байт

| Offset | Type | Поле |
|---:|---|---|
| 0 | `u32` | `trigger_id` |
| 4 | `u8` | `shape` (0 box, 1 sphere, 2 convex) |
| 5 | `u8` | `action` (0 checkpoint, 1 finish, 2 reset, 3 audio, 4 teleport, 5 respawn, 6 message) |
| 6 | `u8` | `once` |
| 7 | `u8` | `reserved` |
| 8 | `f32[3]` | `position` |
| 20 | `f32[4]` | `rotation` |
| 36 | `f32[3]` | `size` |
| 48 | `f32` | `radius_m` |
| 52 | `u32` | `action_index` (индекс чекпоинта / спавна / смещение строки) |
| 56 | `f32` | `cooldown_s` |
| 60 | `u32` | `sound_id` |
| 64 | `u32` | `plane_offset` (в хвост секции `TRIG`) |
| 68 | `u32` | `plane_count` |
| 72 | `u32` | `reserved[2]` |

Плоскости выпуклого объёма дописываются в конец секции `TRIG` массивом `f32[4]`;
`plane_offset` — индекс, а не байтовое смещение.

### 4.19 `COLL` — коллайдер, 64 байта

| Offset | Type | Поле |
|---:|---|---|
| 0 | `u32` | `collider_id` |
| 4 | `u8` | `type` (0 box, 1 convex, 2 trimesh) |
| 5 | `u8` | `surface` (0 concrete … 7 carpet) |
| 6 | `u16` | `flags` (1 solid, 2 one_way, 4 kill, 8 water, 16 no_drone) |
| 8 | `f32[3]` | `position` |
| 20 | `f32[4]` | `rotation` |
| 36 | `f32[3]` | `half_extents` |
| 48 | `f32` | `friction` |
| 52 | `f32` | `restitution` |
| 56 | `u32` | `prim_offset` (в `CBVH`) |
| 60 | `u32` | `prim_count` |

Для `convex` вершины и плоскости лежат в хвосте `COLL` (после массива заголовков):
`f32[3] * vertex_count`, затем `f32[4] * plane_count`.

### 4.20 `CBVH` — BVH коллайдеров, 32 байта на узел

| Offset | Type | Поле |
|---:|---|---|
| 0 | `f32[3]` | `mins` |
| 12 | `f32[3]` | `maxs` |
| 24 | `u32` | `a` |
| 28 | `u32` | `b` |

Лист: `a = first_prim`, `b = count | 0x80000000`. Внутренний узел: `a` и `b` — индексы детей.

### 4.21 `AUDI` — эмиттер, 64 байта

| Offset | Type | Поле |
|---:|---|---|
| 0 | `u32` | `id` |
| 4 | `f32[3]` | `position` |
| 16 | `u32` | `sound_id` (индекс в `STRT`) |
| 20 | `f32` | `gain_db` |
| 24 | `f32` | `radius_m` |
| 28 | `u8` | `loop` |
| 29 | `u8` | `has_cone` |
| 30 | `u16` | `reserved` |
| 32 | `f32[3]` | `cone_dir` |
| 44 | `f32` | `cone_inner_deg` |
| 48 | `f32` | `cone_outer_deg` |
| 52 | `f32` | `cone_outer_gain_db` |
| 56 | `f32` | `pitch_jitter` |
| 60 | `u32` | `reserved` |

### 4.22 `NAVG` — навигация

Заголовок 16 байт: `f32 agent_radius_m`, `f32 max_climb_deg`, `u32 node_count`, `u32 edge_count`.
Узлы — 24 байта: `f32[3] pos`, `f32 clearance_m`, `u32 flags`, `u32 reserved`.
Рёбра — 12 байт: `u16 a`, `u16 b`, `f32 speed_hint_m_s`, `u32 flags` (бит 0 — двунаправленное).

---

## 5. Хеши и валидация

Три хеша, все — xxHash64 (тот же алгоритм, что R10 для состояния симуляции):

| Хеш | Покрытие | Назначение |
|---|---|---|
| `header_hash` | `[0,120)` | детект порчи заголовка до разбора таблицы секций |
| `content_hash` | `[data_start, file_size-8)` | **семантический** хеш: не зависит от паддинга и от порядка секций? — зависит, поэтому секции сортируются детерминированно. CI-гейт: «одинаковый исходник → одинаковый content_hash» |
| `file_hash` (trailer) | `[0, file_size-8)` | целостность файла целиком |

`source_hash` в заголовке — не проверка целостности, а связка «этот бинарь собран из этого
JSON». Компилятор пишет его из канонического JSON (ключи отсортированы, пробелы убраны,
числа — в кратчайшей форме `%.9g`). Гейт CI: `mtlvl_build --check-source` пересобирает
уровень в память и сравнивает `source_hash`; расхождение = правка JSON без пересборки.

Порядок валидации в `rr_level_load` (дешёвые проверки первыми, все — до аллокаций GPU):

1. `size >= 136`, `magic`, `version == 1`, `header_size == 128`, `file_size == size`.
2. `header_hash`.
3. `section_count` в 1…32; таблица целиком внутри `[128, size-8]`.
4. Для каждой секции: `offset % 16 == 0`, `offset >= data_start`, `offset + size <= size-8`,
   монотонность `offset`, `elem_size == 0 || size == count * elem_size`.
5. `file_hash` (trailer).
6. `content_hash`.
7. Семантика: индексы материалов/мешей/текстур/чекпоинтов в диапазоне; `gate.checkpoint_index`
   существует; `mesh.vertex_count <= 60000`; `index_count % 3 == 0`; вершины внутри `MESD`;
   сумма мипов == `TEXI.data_size`; страницы лайтмапов внутри `LMPD`.
8. Бюджеты: `tri_count <= 400000`, `lightmap_count <= 16`, `mesh_count <= 4096`,
   `texture_count <= 2048`. Превышение → `RR_ERR_BUDGET`, а не молчаливая деградация.

Любая ошибка → `RR_ERR_FORMAT` и текст в `rr_last_error()` с номером секции и смещением.

---

## 6. Загрузка в WASM

```js
const res = await fetch("levels/ridge_loop.mtlvl", { cache: "force-cache" });
const buf = await res.arrayBuffer();
const ptr = Module._malloc(buf.byteLength);
Module.HEAPU8.set(new Uint8Array(buf), ptr);
const st = Module._rr_level_load(ptr, buf.byteLength, handlePtr);
Module._free(ptr);
```

Правила:

* буфер передаётся целиком; `rr_level_load` копирует только то, что нужно CPU-стороне
  (заголовки, коллайдеры, гейты), пиксели и вершины остаются в исходном буфере до
  `rr_upload_level`, который загружает их в GL и освобождает staging;
* `fetch` идёт параллельно с загрузкой физики: `mt_app` стартует `cp_create` до прихода
  уровня, но `rr_upload_level` вызывается только после `RR_OK`;
* прогресс — по секциям: после каждой группы (метаданные / геометрия / свет / геймплей)
  загрузчик может отдать кадр «загрузка»;
* на web `force-cache` + `Cache-Control: immutable` на файлы уровней: хеш в имени
  (`ridge_loop.<content_hash>.mtlvl`) исключает устаревший кэш;
* размер: типичный уровень 1.5–4 МБ, что при бюджете пакета < 100 МБ (C6) оставляет
  место на 15–20 уровней. Текстуры внутри `TEXD` — уже сжатые (DXT1/ETC1), распаковки нет.

Десктоп: `mt_fs_read_all` → тот же `rr_level_load`, без копии (буфер выровнен на 16
аллокатором арены).

---

## 7. Детерминизм компилятора

Компилятор обязан выдавать побайтово одинаковый файл при одинаковом входе. Правила:

| Правило | Почему |
|---|---|
| Никаких `time()`, `rand()`, GUID-ов ОС | Один и тот же билд на 3 платформах |
| Сортировка всех массивов по `id`, а не по адресу/хешу | R4 |
| Паддинг всегда нулевой | Байты паддинга входят в `file_hash` |
| Плавающие — только `f32`, без `long double` в промежуточных суммах | Разные x87/SSE дают разные биты |
| Суммы (центроиды, AABB) — фиксированный порядок сложения | R8 |
| `uuid` — из `source_hash`, не из ОС | Воспроизводимость |
| Порядок секций — по `tag`, затем `index` | Не зависит от обхода хеш-таблиц |
| Пути в `STRT` — относительные, с прямыми слэшами | Windows/Linux |
| Компилятор не пишет `mtime`/`author` в бинарь | Метаданные — только в JSON |

CI: `mtlvl_build` дважды в разные каталоги → `cmp` → расхождение = баг.
Дополнительно: сборка на Linux x64, Windows x64 и Linux ARM64 даёт одинаковый
`content_hash` (проверка на 3 уровнях в наборе `tests/levels/`).

---

## 8. Версионирование

| Изменение | Действие |
|---|---|
| Новое поле в конец существующей структуры | `version` не меняется, если поле попадает в `reserved`; иначе `version+1` и миграция |
| Новая секция | `version+1`; старые загрузчики игнорируют неизвестный `tag` (скип по `offset/size`) |
| Перестановка полей | запрещено, только новая версия |
| Удаление | через два минора: сначала `deprecated`, потом удаление |

Загрузчик **обязан** игнорировать неизвестные `tag` (forward compatibility) и падать только
на неизвестной `version`. Это позволяет добавлять `NAVG`/`AUDI` без ломки старых сборок.
