# procedural_textures.md — генератор ретро-текстур и DXT1-энкодер

Версия документа: 1.0 (2026-12-15). Инструмент: `mtool gen-texture` (`mtool 1.0.0`).
Связанные документы: `tool_specs.md` §3.4, `report.md` §5, `binary_format_mtlvl.md` §4.6 (`TEXI/TEXD`),
`perf_budget.md` §3 (VRAM, V-27), `level_schema.json` (`world.lightmap.format`).

## 1. Назначение и границы (эстетика 2000–2005)

Генератор выпускает **только diffuse-текстуры** (256²/512², опционально 64²–1024²), detail-текстуру
(`r8`, умножается в шейдере на двух масштабах) и мелкие RGBA8-таблички/декали. **Нормал-мапов,
specular-карт, PBR, HDR и кубмапов здесь нет** — эпоха 2000–2005: освещение несёт лайтмап
(RGB565, Agent 05), блик металла — константа шейдера + 16×16 cube probe из `world.ambient`.
Текстуры бесшовные (tileable), квантуются под RGB565 (5-6-5) с упорядоченным дизерингом Bayer
4×4 и сжимаются в DXT1/BC1 (8 байт на блок 4×4) с мип-цепочкой.

Выходы одной спеки: PNG-источник (RGBA8/RGB8/индексный), движковые `.mttex` в форматах
`dxt1` (десктоп), `rgb565`/`rgba8`/`r8` (WebGL1-фолбэк без S3TC и detail), JSON-манифест.

## 2. Пайплайн и детерминизм

```mermaid
flowchart LR
    S[spec mt_texgen-1.0] --> P[процедурный синтез<br/>float RGB, toroidal noise]
    P --> Q[квантование<br/>rgb565 / palette / off + Bayer 4×4]
    Q --> PNG[PNG-источник<br/>8-bit, без tIME]
    Q --> M[мип-цепочка<br/>box 2×2, integer]
    M --> D[DXT1-энкодер<br/>4×4 блоки, 2 кандидата]
    M --> R[rgb565 / rgba8 / r8]
    D --> T[.mttex + манифест<br/>PSNR, seam-check, хеши]
    R --> T
```

* **Сид.** `seed_cell = splitmix64(spec.seed ^ xxh64(utf8("tex:<spec.id>:<cell>")) (seed 0))`;
  потоки PCG32 на каждую часть (шум, вариация кирпичей, пятна, ворсинки). Независимость от порядка.
* **Математика.** `mtmath.py` (double, только `+ − * /`, `sqrt`); `math.sin/cos/...` запрещены
  (AST-тест). Для круговых функций (кольца дерева, узоры) — периодический `cos` через `mtmath`.
* **Порядок.** Блоки DXT1 — row-major `(by, bx)`; мипы — от большего к меньшему; ячейки атласа —
  по `(row, col)`; все коллекции в манифесте отсортированы.
* **Нет времени/окружения.** PNG без `tIME`/`tEXt`, zlib-уровень 9, фильтр строк 0; отчёты без
  timestamp и абсолютных путей. Повторный запуск → `cmp` PNG и `.mttex` = 0 (при том же Python/zlib).
  Канонический хеш текстуры (`content_hash`) считается по декодированным пикселям и мипам, а не
  по байтам PNG, — устойчив к версии zlib.

## 3. Toroidal noise (бесшовная основа)

Решётка `P × P` ячеек, индексы по модулю `P` (частота `P` — целое число ячеек на текстуру):

```
h(i, j)   = (xxh64(seed ^ (i mod P)·0x9E3779B1 ^ (j mod P)·0x85EBCA77, 0) >> 40) & 0xFFFFFF
value(i,j)= (h >> 8) / 2^24                                  # [0,1)
fade(t)   = t³·(t·(6t − 15) + 10)                            # квинтическая сглаженность
noise(u,v)= lerp(lerp(v00, v10, fade(fx)), lerp(v01, v11, fade(fx)), fade(fy))
            где x = u·P, fx = x − floor(x), аналогично y
fbm(u,v)  = (Σ_{o=0}^{O−1} gain^o · noise_P·2^o(u,v)) / (Σ gain^o)   # gain=0.5, O=5
```

`u, v ∈ [0,1)` — координаты пикселя `((x+0.5)/W, (y+0.5)/H)`; так как все октавы периодичны с
целым периодом, шов на границе `u=0/1` и `v=0/1` не возникает. Тест `seam_check` (§6) ловит
ошибки периодичности паттернов. Вспомогательные функции: `worley_P` (F1-расстояние до ближайшей
из `K` хешевых точек в ячейке, с toroidal-заворотом — для «оцинковки» и гравия), анизотропный
`fbm` с разными частотами по осям (`freq_u`, `freq_v`).

## 4. Генераторы текстур

Все параметры цветов — RGB в [0,1] (рабочее sRGB-подобное пространство), размеры в пикселях
относительно `size` (512 по умолчанию). Целочисленные параметры периодичности обязаны быть
целыми (иначе exit 1).

### 4.1 `brick` (кирпич)

Параметры: `tile_m` (0.5…4.0; 1.6 — физический размер тайла, для масштаба UV), `rows` (чётное,
8…32; по умолчанию 16), `bricks_per_row` (2…12; 4), `mortar_px` (2…12; 5),
`bevel_px` (0…6; 3), `bond: "running"|"stack"` (running), `colors {brick, brick_var, mortar}`,
`variation` (0…0.25; 0.10), `noise {octaves, frequency, gain, strength}` (5, 8, 0.5, 0.18),
`stains {count, radius_px, strength}` (6, 40, 0.22), `speckle` (0…0.1).
Формула: `bw = W / bricks_per_row`, `bh = H / rows`; для пикселя `(x,y)`: `row = floor(y/bh)`;
`xs = x + (row mod 2)·bw/2` (running); `col = floor(xs/bw) mod bricks_per_row`; локальные
`dx = xs mod bw`, `dy = y mod bh`; `d = min(dx, bw−dx, dy, bh−dy) − mortar_px/2`; `d < 0` — раствор
(цвет `mortar` × fbm-затемнение); иначе цвет = `brick` · (1 + variation·(2·hash(row,col)−1)) ·
fbm-модуляция; при `0 ≤ d < bevel_px` — затемнение к 0.72 (фаска); stains: `fbm_low(u,v)` выше
порога `1 − strength/2` → умножение на `(1 − strength)`. Периодичность: `rows` чётно (сдвиг
running-ряда возвращается через 2 ряда), `bricks_per_row` целое.

### 4.2 `concrete` (бетон)

`base_color` [0.55,0.56,0.54], `mottle` (0…0.4; 0.14), `seams {count, strength}` (горизонтальные
швы опалубки: `count` целое, 2…8; 4; 0.12), `pores {density, radius_px}` (0.002…0.02; 0.004; 1…3),
`cracks {count, length_px, strength}` (0…8; 2; 180; 0.25), `tint` (опц. оттенок).
Формула: `c = base · (1 + mottle·(fbm(u·4, v·4) − 0.5)·2)`; швы: `|y/H·count − round| < 0.012` →
умножение на `1 − strength`; поры: для хешевых точек-кандидатов (сетка 1/√density) круглая
маска радиуса r → затемнение 0.65; трещины: случайное блуждание по toroidal-полю с шагом 1 px
(поток `tex:<id>:crack:<i>`), цвет ×(1−strength).

### 4.3 `metal` (металл)

`style: "galvanized"|"brushed"|"painted"`; `base_color` [0.62,0.64,0.66]; `spangle {cells, contrast}`
(cells 8…40; 24; 0.18 — для galvanized: `worley_P`-ячейки, яркость = 1 + contrast·(hash(cell)−0.5)·2);
`brushed {freq_along, freq_across, strength}` (2, 48, 0.10 — анизотропный fbm для brushed);
`painted {wear_edges}` (истирание по fbm-порогу); `rust {amount, threshold, colors[2]}` (пятна ржавчины:
`fbm` > `1 − amount` → смешивание с ржавчиной по маске, границы рваные);
`rivets {grid_px, radius_px, inset}` (0 — выкл.; сетка заклёпок: круг с бликом сверху-слева,
тенью снизу-справа, периодична при `size % grid_px == 0`).

### 4.4 `grass` (трава)

`palette[4]` (тёмная/средняя/светлая/сухая зелень, напр. [0.13,0.24,0.10], [0.20,0.34,0.12],
[0.31,0.44,0.16], [0.42,0.40,0.20]), `blades {count, length_px, width_px, tilt}` (900, 10, 2, 0.35),
`patches {scale, strength}` (3, 0.18), `noise` (octaves 4, freq 16, strength 0.22).
Формула: фон = смесь palette[0..1] по fbm; `count` ворсинок: позиция и угол из потока
`tex:<id>:blade:<i>`, рисуется отрезок длины `length_px·(0.6…1.4)` с toroidal-переносом по обеим
осям, цвет — palette[1..3] по hash; поверх — `patches`-модуляция (сухие/тёмные пятна). Рисование
ворсинок векторизовано (маска по bounding box каждой ворсинки, порядок i = 0…count−1).

### 4.5 `ground` (земля / асфальт / гравий)

`style: "dirt"|"asphalt"|"gravel"|"sand"`; `base_color` (dirt [0.34,0.26,0.18]; asphalt
[0.18,0.18,0.19]; gravel [0.40,0.38,0.35]; sand [0.62,0.55,0.40]); `noise {octaves, freq, strength}`;
`pebbles {count, radius_px, palette[3]}` (для dirt/gravel: круги с toroidal-переносом, цвет из
palette, лёгкая тень по краю); `cracks {count, strength}` (asphalt); `speckle` (мелкая крупа
±5 % по hash пикселя — «зерно» асфальта). Периодичность: все элементы рисуются с переносом
через границы (toroidal stamp).

### 4.6 `wood` (дерево)

`planks` (целое, 4…16; 8 — доски вдоль V), `seams_px` (2…6; 3), `colors {light, dark}`,
`grain {rings, warp, strength}` (6, 0.35, 0.35), `knots {count, radius_px}` (0…4; 2; 10),
`end_joints` (0 или 2 — торцевые стыки досок в шахматном порядке с периодом 2).
Формула: для доски `p = floor(x / (W/planks))`, локальная `lx ∈ [0,1)` поперёк; вдоль `v`;
`phase = rings·lx + warp·fbm(u_along·2, v·6)`; `g = 0.5 + 0.5·cos(2π·phase)` — кольца (периодичны
по `lx` при целых `rings` и по `v`, т.к. шум toroidal); цвет = lerp(dark, light, g·(0.7+0.3·strength·fbm));
швы между досками (`lx·bw < seams_px` или у правого края) → тёмный цвет; сучки: радиальные кольца
вокруг хешевых центров (torus-расстояние).

### 4.7 `flag_cloth` (ткань флага)

`pattern: "solid"|"stripes"|"hem"`; `colors[3]`; `stripe_count` (целое, делит W; 4 — для stripes);
`weave {strength, period_px}` (0.07, 2); `wrinkles {freq, strength}` (3, 0.12); `stains {strength}` (0.10).
Формула: база — `colors[0]` или полосы `colors[k mod 3]` по `floor(x/W·stripe_count)`; ткань:
`w = ((x/period_px + y/period_px) mod 2 < 1 ? +1 : −1)` — «переплетение» (при `period_px = 2` —
шахматка 1 px, периодична при чётном W); цвет `· (1 + weave.strength·w + wrinkles.strength·(fbm_aniso − 0.5) + stains·(fbm_low − 0.5))`.
Для флага используется `prop`-вершина с градиентом `col.rgb` и весом качания `col.a` (§`procedural_meshes.md` §5).

### 4.8 `markings` (разметка)

`style: "hazard"|"checker"|"chevron"|"arrow"|"stripe"`; `colors[2]`; `repeats` (целое, делит W/H);
`background` (`null` → прозрачный RGBA8-декаль, иначе RGB); `line_px` (ширина линии).
* `hazard`: диагональные полосы: `((x + y)·repeats / W) mod 2 < 1` → color0/color1 (seamless при
  целых `repeats`, чётном числе полос по периметру);
* `checker`: клетки `repeats × repeats` (2 цвета, повёрнутые на 45° не делаем);
* `chevron`: шевроны `>`, повторяются `repeats` раз по X, зазор `line_px`;
* `arrow`: стрелка на прозрачном фоне (декаль на ворота/асфальт), `line_px` — толщина;
* `stripe`: продольные полосы (парковка/старт), `repeats` полос.
Для `background = null` формат по умолчанию `rgba8` (PNG RGBA), DXT1 не применяется (альфа не
поддерживается нашим энкодером в v1 — только opaque-режим 4 цветов).

### 4.9 `detail` (detail-текстура)

Серый `r8` 256² (или 128²): `fbm` (octaves 4, freq 16, gain 0.5) → `v = 0.5 + contrast·(fbm − 0.5)`
(contrast 0.5…1.0; 0.7), квантование в 8 бит. В шейдере: `base · (detail(u·k1)·detail(u·k2) · 2)`
(два масштаба, k1 = 8, k2 = 37 — несоизмеримые тайлы, как в 2000-х).

### 4.10 `label` (табличка/баннер с текстом) и `atlas`

`label`: `text` (ASCII 1…16 символов), `size: [256, 64]` (стороны 64…1024, степень 2), `font:
"5x7"` (встроенный растровый шрифт), `scale_px` (2…8; 4), `text_color`, `bg_color` (или `null` →
прозрачный фон RGBA8), `border_px`. Текст центрируется; непечатаемые символы → exit 1. Формат по
умолчанию `rgba8` (PNG RGBA). Шрифт 5×7 (ASCII 32…126, 95 глифов, 5 байт на столбец) встроен в
`mtool/texture/font5x7.py` — детерминирован, без внешних TTF.

`atlas`: `size: [512,512]` или `[1024,1024]`, `grid: [cols, rows]`, `cells[]: {name, generator,
params, rect: [col, row]}` (ячейка = `size/cols × size/rows`, кратна 4). Каждая ячейка
генерируется своим потоком `tex:<id>:<name>` и квантуется отдельно; мипы считаются внутри ячейки
(clamp-to-cell), затем собираются в общий мип; UV-прямоугольники ячеек попадают в манифест
(`atlas.cells[]: {name, uv_rect: [u0,v0,u1,v1]}`). Пример: 512² = 2×2 ячейки 256² (листва×2,
таблички×2) или 4×2 ячейки 128×256.

## 5. Квантование, палитра, дизеринг

**Bayer 4×4** (порог `b = B[y&3][x&3] / 16`, `B` — классическая матрица):
```
B = [[ 0,  8,  2, 10],      b ∈ {0, 1/16, …, 15/16}
     [12,  4, 14,  6],
     [ 3, 11,  1,  9],
     [15,  7, 13,  5]]
```
**Режим `rgb565` (по умолчанию, ретро-вид):** для каждого канала с `L` ступенями (`L_r = 31`,
`L_g = 63`, `L_b = 31`): `q = clamp(floor(v·L + b), 0, L)`; хранение в PNG — 8-битное расширение
`q8 = (q << (8−n)) | (q >> (2n−8))` (для 5 бит: `(q<<3)|(q>>2)`; для 6 бит: `(q<<2)|(q>>4)`).
Без дизеринга (`dither: "none"`): `q = round(v·L)`.
**Режим `rgb332`:** `L = 7, 7, 3`. **Режим `off`:** без квантования (24-бит RGB).
**Режим `palette`:** палитра `palette.colors[]` (≤ 256, RGB8) + `spread` (0…0.12; 0.05):
`v' = clamp(v + (b − 0.5)·spread)`; ближайший цвет по сумме квадратов разностей (int),
tie → меньший индекс; PNG пишется индексным (color type 3, PLTE), движковый `.mttex` — RGB8 →
DXT1/rgb565. Встроенные палитры (пример): `quake16` (16 цветов), `brick12`, `metal8`, `grass16`
— задаются в спеке явным списком (воспроизводимость важнее компактности).

## 6. Бесшовность и проверка шва

Гарантия: toroidal noise (§3) + целочисленная периодичность паттернов (валидируется: `rows`,
`bricks_per_row`, `stripe_count`, `repeats`, `planks`, `rings`, `grid_px` — целые; `grid_px`
делит `size`; `rows` чётно для running-bond). Проверка на готовом 8-битном изображении:
```
wrap_dx = mean_y |I[0,y] − I[W−1,y]|,  inner_dx = mean_{x=1..W−1, y} |I[x,y] − I[x−1,y]|
dx_ratio = wrap_dx / max(inner_dx, 1/255);  аналогично dy_ratio по вертикали
pass = (0.60 ≤ dx_ratio ≤ 1.30) и (0.60 ≤ dy_ratio ≤ 1.30)
```
Результат — `seam {dx_ratio, dy_ratio, pass}` в манифесте; `pass = false` → предупреждение
`TEX-W-SEAM` (не exit 1, если `tileable: true` и это не `hazard`/`checker` с известным швом).
Нетайлящиеся (`tileable: false`: `label`, `markings/arrow`) проверку пропускают.

## 7. Мипмапы

Уровни: `mip_count = log2(max(W,H)) + 1` (512² → 10, 256² → 9, до 1×1). Даунсэмпл — целочисленный
box 2×2 в 8-битном пространстве после квантования:
`m[x,y] = (p[x0,y0] + p[x1,y0] + p[x0,y1] + p[x1,y1] + 2) >> 2` по каждому каналу (усреднение
квантованных значений — как в софтверных рендерах эпохи, без «плавающего» линейного света).
Для `atlas` мип считается внутри ячейки (за границу ячейки не заходит) и затем ячейки
собираются в общий мип. Каждый мип кодируется в DXT1/rgb565 **независимо** (без перекодирования
из предыдущего мипа). Пиксели для блочных форматов: сторона ≥ 4 и кратна 4 на всех уровнях,
кроме 2×2/1×1 — эти уровни кодируются как один блок 4×4 с заполнением остальных пикселей
копией существующих (декодер вернёт корректный угол). Размеры данных (байт):

| Формат | 256², мипы | 512², мипы | Формула |
|---|---:|---:|---|
| DXT1 | 43 704 | 174 776 | `Σ max(1,w/4)·max(1,h/4)·8` |
| RGB565 | 174 762 | 699 050 | `Σ w·h·2` |
| RGBA8 | 349 524 | 1 398 100 | `Σ w·h·4` |
| R8 | 87 381 | 349 525 | `Σ w·h·1` |

## 8. DXT1/BC1-энкодер (упрощённый, детерминированный)

Блок 4×4 (16 пикселей RGB8) → 8 байт: `c0 u16 LE`, `c1 u16 LE`, `idx u32 LE` (2 бита на пиксель,
пиксель `(x,y)` — биты `2·(4y+x)`, младшие первыми). Всегда 4-цветный режим (`c0 > c1` как
16-битные числа); прозрачность (3-цветный режим) не используется.

1. **Упаковка цвета в RGB565:** `r5 = (r·31 + 127)//255`, `g6 = (g·63 + 127)//255`,
   `b5 = (b·31 + 127)//255`; `pack = (r5<<11) | (g6<<5) | b5`. Расширение (эталонный декодер):
   `r8 = (r5<<3)|(r5>>2)`, `g8 = (g6<<2)|(g6>>4)`, `b8 = (b5<<3)|(b5>>2)`.
2. **Кандидат A (min/max):** по каналу `hi = max`, `lo = min`; `c0 = pack(hi)`, `c1 = pack(lo)`;
   если `c0 < c1` — обмен; если `c0 == c1` — блок постоянный (см. п. 5).
3. **Кандидат B (уточнение средними):** палитра A: `p0 = c0`, `p1 = c1`, `p2 = (2p0+p1+1)/3`,
   `p3 = (p0+2p1+1)/3` (поканально, 8-бит, целочисленно). Каждый пиксель относится к группе 0
   (если ближе к `p0`, чем к `p1`) или 1. Новые концы — средние по группам:
   `mean = (Σ + n//2)//n` по каналу; упаковка в 565, упорядочивание `c0 > c1`; пустая группа или
   равенство — кандидат B недействителен.
4. **Выбор индексов и оценка:** для кандидата строится палитра из 4 цветов (расширение в 8 бит;
   `p2 = (2·a + b + 1)//3`, `p3 = (a + 2·b + 1)//3` поканально); для каждого пикселя — индекс
   минимального SSE (tie → меньший индекс); SSE блока — сумма минимумов. Выбирается кандидат с
   меньшим SSE, tie → A. (`quality: "refine2"` в спеке — вторая итерация п. 3 от выбранного
   кандидата, та же логика выбора; используется для мелкого текста/разметки.)
5. **Постоянный блок:** если все 16 пикселей после квантования дают `c0 == c1 == v`: при `v > 0`
   кодируется `c0 = v`, `c1 = v − 1`, все индексы 0 (цвет = `v`, ошибка 0); при `v == 0` —
   `c0 = 1`, `c1 = 0`, все индексы 1 (цвет 0).
6. **Хранение:** блоки row-major `(by, bx)`; каждый мип кодируется отдельно.
7. **PSNR:** по всему изображению (каждому мипу отдельно и суммарно):
   `MSE = mean((src8 − dec8)²)` по трём каналам, `PSNR = 10·log10(255² / MSE)` (при `MSE = 0` —
   `null` и флаг `lossless`). Эталонный декодер — формулы п. 1/4 (аппаратные декодеры отличаются
   на ≤ 1/255; PSNR — оценка). Ожидаемые диапазоны (оценка, не замер): кирпич/бетон 34–40 дБ,
   металл 38–45 дБ, трава 30–35 дБ, разметка 34–40 дБ. CI-порог: `psnr_db ≥ 30` (кроме `label`
   и `arrow`, где RGBA8).

## 9. Атласы

* Ячейки `size/cols × size/rows` кратны 4 (DXT1-блоки не пересекают границы ячеек).
* Каждая ячейка генерируется и квантуется независимо (свой поток), поэтому бесшовность внутри
  ячейки не обязательна (`tileable` у ячейки наследуется от генератора).
* Мипы: per-cell box-фильтр (clamp-to-cell) → сборка общего мипа → DXT1.
* UV-прямоугольники ячеек: `u0 = col/cols`, `v0 = row/rows`, `u1 = (col+1)/cols`, `v1 = (row+1)/rows`
  (в манифесте `atlas.cells[]`); движок адресует ячейку через `material.uv_scale/uv_offset` или
  `uv1`-развёртку.

## 10. Формат `.mttex` (DDS/KTX-подобный блок) и манифест

**`.mttex` v1** (little-endian, pack(1), заголовок 40 Б, данные с offset 48, трейлер xxHash64):

| Смещение | Поле | Значение |
|---:|---|---|
| 0 | `magic[8]` | `"MTTEX\0\0\0"` |
| 8 | `u32 version` | `1` |
| 12 | `u32 header_size` | `40` |
| 16 | `u32 format` | `0 rgba8`, `1 rgb565`, `2 dxt1`, `7 r8` (нумерация как `TEXI.format`) |
| 20 | `u32 width` | 64…1024, степень 2 |
| 24 | `u32 height` | |
| 28 | `u32 mip_count` | 1…11 |
| 32 | `u32 flags` | бит 0 — `tileable`, бит 1 — `atlas`, бит 2 — `has_alpha`, биты 3–31 — 0 |
| 36 | `u32 data_size` | сумма байт мип-цепочки |
| 40 | `u64 reserved` | `0` |
| 48 | `u8 data[data_size]` | мипы подряд от большего к меньшему; блочный: `max(1,w/4)·max(1,h/4)·8`, сырой: `w·h·bpp` |
| 48+`data_size` | `u64 file_hash` | xxHash64 (seed 0) от `[0, 48+data_size)` |

Итоговые размеры файла: DXT1 512² — 174 832 Б, 256² — 43 760 Б; RGB565 512² — 699 106 Б,
256² — 174 818 Б; RGBA8 512² — 1 398 156 Б; R8 256² — 87 437 Б. PNG-источник 512² RGB —
80–260 КБ (оценка: zlib 9 на процедурных текстурах), на диск пакета не попадает (только в репо).

**Манифест `mt_texture_manifest-1.0`:** `schema`, `format_version`, `tool {name, version,
generator}`, `id`, `asset_id` (`tex://<id>`), `spec`, `spec_hash`, `generator`, `seed`,
`size [w,h]`, `tileable`, `quantize {mode, dither, palette_size}`, `seam {dx_ratio, dy_ratio, pass}`,
`formats[] {format, mip_count, data_size, file_size, file_hash, content_hash, psnr_db, mse}`,
`png {path, size_bytes, pixel_hash}`, `atlas` (`null` или `{cols, rows, cells[]}`),
`outputs[] {path, size_bytes, hash}`, `warnings[]`, `report_hash`. `content_hash` — xxHash64
канонического описания `(width, height, format, mip_count, flags, data)` (декодированные мипы).

## 11. JSON-описание `mt_texgen-1.0`

Обязательные поля: `format_version: "1.0"`, `generator`, `id` (`^[a-z0-9][a-z0-9_./-]{0,127}$`),
`seed` (u32), `size: [w, h]` (степени 2, 64…1024), `params` (набор по генератору §4),
`quantize {mode: "off"|"rgb565"|"rgb332"|"palette", dither: "bayer4"|"none", palette?}`,
`tileable` (bool), `mips` (bool, по умолчанию true), `formats` (подмножество
`png,dxt1,rgb565,rgba8,r8`; по умолчанию `["png","dxt1"]`). Неизвестный параметр/генератор → exit 1.
Пример (полный — `examples/gen_texture_brick.json`):

```json
{
  "format_version": "1.0",
  "generator": "brick",
  "id": "shared/brick_red",
  "seed": 4201,
  "size": [512, 512],
  "tileable": true,
  "mips": true,
  "quantize": { "mode": "rgb565", "dither": "bayer4" },
  "formats": ["png", "dxt1", "rgb565"],
  "params": {
    "rows": 16, "bricks_per_row": 4, "bond": "running",
    "mortar_px": 5, "bevel_px": 3,
    "colors": { "brick": [0.55, 0.21, 0.15], "brick_var": 0.08, "mortar": [0.62, 0.60, 0.56] },
    "variation": 0.10,
    "noise": { "octaves": 5, "frequency": 8, "gain": 0.5, "strength": 0.18 },
    "stains": { "count": 6, "radius_px": 48, "strength": 0.22 }
  }
}
```

## 12. Таблица примеров и размеров

| ID | Генератор | Размер | Форматы | Квант./дизер. | PNG (оценка) | DXT1+мипы | PSNR (оценка) | Тайлинг |
|---|---|---|---|---:|---:|---:|---:|---|
| `shared/brick_red` | brick | 512² | png, dxt1, rgb565 | rgb565 / Bayer4 | 150–220 КБ | 174 776 Б | 36–40 дБ | да |
| `shared/brick_grey` | brick | 512² | png, dxt1 | palette 12 / Bayer4 | 60–120 КБ | 174 776 Б | 34–38 дБ | да |
| `shared/concrete_wall` | concrete | 512² | png, dxt1, rgb565 | rgb565 / Bayer4 | 140–220 КБ | 174 776 Б | 36–40 дБ | да |
| `shared/metal_galv` | metal (galvanized) | 256² | png, dxt1 | rgb565 / Bayer4 | 50–90 КБ | 43 704 Б | 38–44 дБ | да |
| `shared/metal_painted_rust` | metal (painted+rust) | 512² | png, dxt1 | rgb565 / Bayer4 | 120–200 КБ | 174 776 Б | 36–42 дБ | да |
| `shared/grass_field` | grass | 512² | png, dxt1 | palette 16 / Bayer4 | 80–160 КБ | 174 776 Б | 30–35 дБ | да |
| `shared/ground_dirt` | ground (dirt) | 512² | png, dxt1 | rgb565 / Bayer4 | 150–230 КБ | 174 776 Б | 34–38 дБ | да |
| `shared/asphalt_tarmac` | ground (asphalt) | 512² | png, dxt1 | rgb565 / Bayer4 | 160–240 КБ | 174 776 Б | 34–38 дБ | да |
| `shared/wood_planks` | wood | 512² | png, dxt1 | rgb565 / Bayer4 | 110–190 КБ | 174 776 Б | 36–40 дБ | да |
| `shared/flag_cloth` | flag_cloth | 256² | png, dxt1 | rgb565 / Bayer4 | 40–80 КБ | 43 704 Б | 36–40 дБ | да |
| `shared/hazard_stripes` | markings (hazard) | 256² | png, dxt1 | palette 8 / Bayer4 | 15–40 КБ | 43 704 Б | 38–44 дБ | да |
| `shared/arrow_decal` | markings (arrow) | 128² | png, rgba8 | off | 2–6 КБ | — | lossless | нет |
| `shared/detail_noise` | detail | 256² | png, r8 | off | 40–80 КБ | 87 381 Б (r8) | lossless | да |
| `shared/foliage_atlas` | atlas 2×2 (leaf×2, bush, grass tuft) | 512² | png, dxt1 | rgb565 / Bayer4 | 90–170 КБ | 174 776 Б | 32–37 дБ | нет (UV-ячейки) |
| `shared/banner_gate01` | label «GATE 01» | 256×64 | png, rgba8 | off | 2–5 КБ | 87 388 Б (rgba8+мипы) | lossless | нет |

Бюджет VRAM (V-27): сумма мипов текстур ≤ 64 МБ на уровень; 512² DXT1 = 0,167 МБ, поэтому
даже 100 уникальных 512²-текстур = 16,7 МБ. WebGL1-фолбэк `rgb565` для 512² — 0,667 МБ на
текстуру, поэтому в `.mtlvl` для web предпочтительны 256²-варианты (или общий атлас).

## 13. Тесты

| Тест | Что проверяет |
|---|---|
| `test_tex_determinism` | все генераторы ×2 → `cmp` PNG и `.mttex` = 0 |
| `test_tex_seam` | `seam.pass = true` для всех `tileable: true` генераторов на 256² и 512² |
| `test_tex_rgb565_dither` | эталонная матрица Bayer 4×4: значения на решётке 5-6-5, статистика ошибки без смещения |
| `test_tex_png_writer` | PNG читается обратно (свой reader + `zlib`): цвет, размер, отсутствие ancillary-чанков |
| `test_tex_dxt1_block` | 4×4 блоки: c0 > c1, индексы 2 бита, расшифровка эталонным декодером, PSNR ≥ порога |
| `test_tex_dxt1_constant` | постоянный блок (цвет 0 и ненулевой) декодируется без ошибки |
| `test_tex_mips` | `mip_count = log2(size)+1`, сумма `data_size` совпадает с формулой §7 |
| `test_tex_atlas` | ячейки не пересекаются, UV-прямоугольники в манифесте, мипы без bleed между ячейками |
| `test_tex_label_font` | «GATE 01»: 7 символов, непустые глифы, RGBA8, детерминированный `pixel_hash` |
| `test_tex_no_libm` | AST-скан `texture/*` на `math.sin/cos/…`, `time`, `random`, `hash()` |
| `test_tex_psnr_gate` | `psnr_db ≥ 30` для всех DXT1-текстур набора (кроме lossless-исключений) |
| `test_tex_mttex_layout` | заголовок 40 Б, данные с 48, `file_hash`, `content_hash` по мипам |
