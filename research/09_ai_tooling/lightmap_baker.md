# lightmap_baker.md — CPU-бейкер лайтмапов `mtbake` (C11)

Версия документа: 1.0 (2026-12-15). Инструмент: `mtbake 1.0.0` (`tools/mtbake/`), обёртка
`mtool bake-lightmaps` / `mtool bake-level`. Связанные документы: `tool_specs.md` §2, §3.5, §7;
`report.md` §5, §8; Agent 05: `report.md` §5.2, `perf_budget.md` §3, `binary_format_mtlvl.md` §4.7.

## 1. Задача и границы

`mtbake` запекает освещение статической геометрии уровня в **страницы лайтмапов 512² RGB565**:
прямой солнечный свет с мягкими тенями, небо/ambient, ambient occlusion, **1 bounce** радиосити
(патчи 1 м², иерархический расчёт как у Agent 05 §5.2), dilate 2 текселя, упаковка skyline,
`overbright_scale = 2.0`. Плотность по умолчанию — 8 люкселей/м (люксель 12,5 см), лимит страниц —
`max_pages` (≤ 8, V-26). Выход: `lightmaps/lm_index.json` (LMPI-совместимый), `page_NNN.bin`
(сырые RGB565, little-endian), `bake_report.json`.

Не входит: развёртка UV1 (чарты приходят из `gen-mesh`/компилятора), финальная сериализация
`.mtlvl` (Agent 05, `mtlvl_build`), тени реального времени. `mtbake` собирается только для
хостов (Win/Linux x64, Linux ARM64); в WASM не собирается (CONSTRAINTS §5: host-инструмент).

## 2. Архитектура

```mermaid
flowchart TB
    subgraph IN["Вход"]
        SC[scene.mtbs<br/>треугольники, поверхности, чарты, свет]
    end
    subgraph CORE["libmtbake (C11, статическая библиотека)"]
        BVH[bvh.c<br/>SAH binned 12, leaf ≤ 4]
        LUX[luxel.c<br/>растеризация чартов, мир. позиции]
        DIR[direct.c<br/>солнце 16 spp + небо 32 spp]
        AO[ao.c<br/>32 луча, радиус 2 м]
        RAD[radiosity.c<br/>патчи 1 м², patch-patch, 3-NN, hero 64]
        DIL[dilate.c<br/>BFS 2 текселя]
        PACK[pack.c<br/>skyline, страницы 512²]
        ENC[encode.c<br/>overbright ×2, RGB565 LE]
        POOL[pool.c<br/>пул потоков, фикс. слияние]
    end
    subgraph OUT["Выход"]
        LMI[lightmaps/lm_index.json]
        PGB[lightmaps/page_NNN.bin]
        REP[bake_report.json]
    end
    SC --> LUX --> DIR --> AO --> RAD --> DIL --> PACK --> ENC --> PGB
    PACK --> LMI
    ENC --> REP
    BVH -.-> DIR & AO & RAD
    POOL -.-> DIR & AO & RAD
```

| Файл | Ответственность | Потоки |
|---|---|---|
| `scene.c` | чтение `.mtbs`, проверка magic/version/хешей, нормализация | вызывающий |
| `bvh.c` | SAH-построение (12 корзин, leaf ≤ 4, tie-break по индексу примитива), обход, Мёллер–Трумбор | read-only после построения |
| `luxel.c` | чарты → сетка люкселей, world pos/normal в центрах, привязка к сетке 1/d | по work-unit |
| `direct.c` | солнце (диск, angular radius) + небо (градиент) | по work-unit |
| `ao.c` | косинусно-взвешенная полусфера, 32 луча, `ao_radius_m = 2.0` | по work-unit |
| `radiosity.c` | патчи 1×1 м, `E_ind` в центрах патчей, интерполяция 3-NN, hero-люксели | по патчам/юнитам |
| `dilate.c` | заполнение 2 текселей паддинга BFS от валидных текселей | один поток (дёшево) |
| `pack.c` | skyline-упаковка чартов в страницы 512², `lm_index.json` | один поток |
| `encode.c` | `L/2 → RGB565 LE`, `pages_hash`, отчёт | один поток |
| `pool.c` | пул потоков: pthreads (POSIX) / Win32 threads (Windows), очередь юнитов | — |

Сборка: C11, `-O2 -ffp-contract=off -fno-fast-math -fno-unsafe-math-optimizations -Wall -Wextra
-Werror` (GCC/Clang), MSVC `/O2 /fp:strict /W4`; без `-march=native`, без `-mfma`; линковка с
`libm` только ради `sqrtf` (IEEE-exact) — трансцендентные `sinf/cosf/expf/powf` запрещены
(свои `mtb_sin/mtb_cos` в `detmath.c`, полиномы double, как `mtmath.py`). Все аллокации — через
арену `mtb_arena`; в цикле трассировки `malloc` нет. Публичный заголовок — `include/mt_api/mt_tools.h`
(`report.md` §4): `mtb_scene_load`, `mtb_bake`, `mtb_result_free`.

## 3. Входная сцена `.mtbs`

Внутренний бинарный формат (LE, pack(1), паддинг нулевой), создаётся `mtool bake-lightmaps`:

| Смещение | Поле | Описание |
|---:|---|---|
| 0 | `magic[8]` | `"MTBS\0\0\0\0"` |
| 8 | `u32 version` | `1` |
| 12 | `u32 header_size` | `64` |
| 16 | `u32 surface_count` | поверхности (static_geometry) |
| 20 | `u32 tri_count` | треугольники (после merge статики) |
| 24 | `u32 settings_json_bytes` | длина JSON настроек |
| 28 | `u32 reserved` | `0` |
| 32 | `u64 source_hash` | = master seed (R5) |
| 40 | `u64 input_hash` | xxHash64 канонических bake-входов |
| 48 | `u64 settings_offset` | `= 64` |
| 56 | `u64 tri_offset` | 16-aligned, после JSON и таблицы поверхностей |
| 64 | JSON настроек | UTF-8, `settings_json_bytes`, добивка нулями до 16 |
| … | `surfaces[surface_count]` | 48 Б: `surface_id u32`, `flags u32`, `albedo f32[3]`, `emissive f32`, `luxels_per_meter f32`, `tri_first u32`, `tri_count u32`, `chart_count u32`, `pad u32` |
| `tri_offset` | `triangles[tri_count]` | 64 Б: `p0,p1,p2 f32[3]`, `n f32[3]`, `surface_id u32`, `mat_slot u16`, `flags u16`, `pad u32` |
| … | `charts[Σ chart_count]` | 80 Б: `chart_id u32`, `surface_id u32`, `axis u32`, `origin f32[3]`, `axis_u f32[3]`, `axis_v f32[3]`, `min_p f32[2]`, `extent_m f32[2]`, `density f32`, `width_luxels u32`, `height_luxels u32`, `tri_first u32`, `tri_count u32` |
| конец−8 | `file_hash u64` | xxHash64 от `[0, size−8)` |

Флаги поверхности: бит 0 `receive_shadow`, бит 1 `cast_shadow`, бит 2 `unlit` (сразу flat-цвет),
бит 3 `vertex_mode` (без страниц), бит 4 `flat_mode`. JSON настроек (фрагмент):
```json
{
  "sun": { "direction": [-0.42, 0.72, 0.55], "color": [1.0, 0.92, 0.78], "intensity": 2.2, "angular_radius_deg": 0.6 },
  "sky": { "kind": "gradient", "zenith_color": [0.10, 0.20, 0.42], "horizon_color": [0.62, 0.58, 0.50], "ground_color": [0.16, 0.14, 0.12] },
  "ambient": { "color": [0.24, 0.27, 0.33], "intensity": 1.0 },
  "lightmap": { "page_size": 512, "format": "rgb565", "max_pages": 8, "default_luxels_per_meter": 8, "overbright_scale": 2.0, "bounce": 1 },
  "bake": { "quality": "normal", "hero_share": 0.10, "hero_luxel_limit": 30000, "ao_radius_m": 2.0, "patch_size_m": 1.0, "bounce_radius_m": 30.0 }
}
```
`sun.direction` — единичный вектор **на** солнце (как в схеме), `angular_radius_deg` 0.1…10.

## 4. BVH и трассировка

* **Построение:** SAH, 12 корзин по каждой оси (binned SAH), стоимость `C = C_trav + (A_L/A)·N_L +
  (A_R/A)·N_R`; лист — ≤ 4 примитива; выбор оси/разбиения — минимум стоимости, tie-break: ось
  `x < y < z`, затем меньший номер корзины. Узлы и листья нумеруются в порядке обхода
  (pre-order) — раскладка детерминирована. Узел 32 Б (AABB 24 Б + `a/b` 8 Б, как `CBVH`).
* **Треугольник:** Мёллер–Трумбор в float32, без backface culling (двусторонние поверхности),
  `t > 1e-4` м, `u,v ≥ 0`, `u+v ≤ 1`; пересечение с `surface_id` целиком (поверхность не
  исключается); луч стартует из `x + n·1e-3` и `x + d·1e-3`, чтобы не ловить самопересечение.
* **Видимость:** `V(a,b) = 1`, если луч `a → b` не пересекает ни одного треугольника (с учётом
  флага `cast_shadow`; объекты с `cast_shadow = 0` не входят в BVH). Для соседних патчей одной
  поверхности (`|c_i − c_j| < 0.75 м`) пара пропускается (вклад ~0).
* **Цена луча (оценка):** обход BVH — в среднем 25–45 AABB-тестов, 2–5 тестов треугольников;
  на скалярном ядре 2.4 ГГц без AVX2 ≈ **0,65 мкс/луч** (диапазон 0,5–0,8). Замер — `mtbake --bench`.

## 5. Люксели и чарты

Чарты приходят в `.mtbs` (из `gen-mesh`, `procedural_meshes.md` §9, или из развёртки компилятора
Agent 05 §5.2). Для чарта с базисом `(origin, axis_u, axis_v)` и точкой `p` на грани:
```
pu = dot(p − origin, axis_u),  pv = dot(p − origin, axis_v)
iu = floor((pu − min_p) / s),  iv = floor((pv − min_p) / s),  s = 1 / density   (density = 8 → s = 0.125 м)
```
Чарт растеризуется в собственный прямоугольник `width_luxels × height_luxels` (по вершинам
треугольников в `(pu, pv)`: edge-функции, центр люкселя `(iu + 0.5)·s + min_p`). Люксель хранит:
`world_pos` (восстановлен по барицентрике), `normal` (грань), `surface_id`, `albedo` (из
поверхности), флаги. Люксели вне треугольников (паддинг 2 текселя вокруг чарта) помечаются
невалидными и заполняются на шаге dilate. При 8/м поверхность 3,5×2,5 м даёт 28×20 люкселей
(как Agent 05 §5.2). Частота дискретизации достаточна для теней λ ≥ 2·s = 0,25 м; мелкие детали
(кромки балок) запекаются в вершинный AO (`ca`) генератора.

## 6. Прямое освещение

Для люкселя `x` с нормалью `n` и альбедо `ρ`:
```
cosθ_s = max(0, dot(n, L_sun))
V_sun  = (1/N_sun) · Σ_{k=0}^{N_sun−1} V(x, L_sun_k)        # N_sun = 16 (fast 8, high 32)
L_sun_k: равномерное по диску солнца (Hammersley base 2 + поворот потока юнита),
         угловой радиус sun.angular_radius_deg (по умолчанию 0.6°)
E_direct = sun.color · sun.intensity · cosθ_s · V_sun
```
Небо: градиент по направлению луча `d`: выше горизонта — `lerp(horizon, zenith, saturate(d.y)^0.6)`,
ниже — `lerp(horizon, ground, saturate(−d.y)^0.5)`. Полусферные 32 луча (косинусно-взвешенные,
Hammersley + поворот потока юнита) дают видимость и цвет неба:
```
E_sky_raw = (1/32) · Σ_k V(x, d_k) · sky_color(d_k) · π        # интеграл по полусфере, нормированный
E_ambient = (ambient.color · ambient.intensity) · π
E_sky     = AO(x) · (E_ambient + 0.5·E_sky_raw)                # AO применяется к небу/ambient (flags bit0)
```
`unlit`-поверхности получают `E = ρ·π` (или emissive), без трассировки. AO:
`AO(x) = (1/32)·Σ_k V(x, d_k)` по тем же 32 лучам с ограничением длины `ao_radius_m = 2.0 м`
(луч обрезается на 2 м; пересечение дальше не считается окклюзией). Луч с `d.y < 0` может
встретить землю (она в BVH) — это корректно затемняет нижнюю полусферу у пола.

## 7. 1 bounce радиосити (патчи 1 м², иерархия Agent 05 §5.2)

**Патчи.** Каждая запекаемая поверхность режется на патчи ~1×1 м: сетка в `(pu, pv)` с шагом
`patch_size_m = 1.0`; патч существует, если его центр покрыт треугольником; площадь `A_p` —
сумма площадей треугольников в ячейке (обычно ≤ 1,2 м²); центроид `c_p` — по площади; нормаль
`n_p` — средняя по площади (единичная); альбедо `ρ_p` — среднее по площади. Типично
`N ≈ 2000` патчей (сцена B — 1 984).

**Излучение патча:** `L_p = ρ_p · E_p / π`, где `E_p = E_direct(c_p) + E_sky(c_p)` (без AO-множителя
к bounce; AO уже в `E_sky`). Источники: солнце + небо. Эмиссивные материалы: `L_p += emissive`.

**Шаг 1 — `E_ind` в центрах патчей (patch-patch):**
```
E_ind(c_i) = Σ_{j ≠ i, |c_i − c_j| ≤ R_b}  L_j · A_j · max(0, cosθ_i) · max(0, cosθ_j) · V(c_i, c_j) / (π · d²)
cosθ_i = dot(n_i, (c_j − c_i)/d),  cosθ_j = dot(n_j, (c_i − c_j)/d),  d = |c_j − c_i|,  R_b = 30 м
```
Пар `N(N−1)/2` = 1 984·1 983/2 = **1 967 136** (≈ 2 млн), по одному лучу видимости на пару;
пара с `cosθ_i ≤ 0` или `cosθ_j ≤ 0` отбрасывается без луча. Параллелизм — по целевым патчам
`i`; суммирование по `j` — в порядке возрастания индекса патча (фиксированный порядок, R8).
Патчи нумеруются по `(surface_id, patch_row, patch_col)` — детерминированно.

**Шаг 2 — перенос на люксели (3 ближайших патча):** для люкселя `x` выбираются 3 патча с
наибольшим `w_j = max(0, cosθ_j(x)) / max(d_j², 0.25)` среди патчей с `d_j ≤ R_b` и
`cosθ_x = dot(n_x, (c_j − x)/d_j) ≥ 0`; `E_ind(x) = Σ_{k=1..3} w_k·E_ind(c_k) / Σ w_k`.
Лучей не требуется (O(N) на люксель по сетке патчей с отсечением по R_b; на 300k люкселей —
≈ 0,1–0,2 с).

**Шаг 3 — «геройские» люксели (точный расчёт):** поверхности-герои (ворота, стартовая арка,
фасады у старта) — до `hero_luxel_limit = 30 000` люкселей (≈ 10 % при 300k; при превышении
лимита выбираются люксели с наибольшим `L_p`-весом — детерминированно по `(surface_id, luxel_idx)`).
Для каждого герой-люкселя берутся **64 патча с наибольшим вкладом**
`L_j·A_j·max(0,cosθ_x)·max(0,cosθ_j)/max(d², 0.25)` (tie — меньший `patch_id`), для каждого —
луч видимости, сумма точная по этим 64 вкладам:
```
E_ind_hero(x) = Σ_{j ∈ top64(x)}  L_j · A_j · max(0, cosθ_xj) · max(0, cosθ_jx) · V(x, c_j) / (π · d²)
```
(30 000 × 64 = 1 920 000 лучей; отбрасывание хвоста за пределами top-64 — < 2 % энергии
на типичной сцене; для остальных люкселей — шаг 2.)

**Итог:** `L(x) = ρ_x/π · (E_direct(x) + E_sky(x) + E_ind(x)) + emissive_x`.
`bounce = 0` — шаги 1–3 пропускаются; `bounce = 2` — шаг 1 повторяется с `L_p' = ρ_p·E_ind(c_p)/π`
(второй отскок), шаги 2–3 без изменений.

## 8. Dilate, упаковка, RGB565 + overbright ×2

1. **Dilate 2 текселя.** Для каждого чарта невалидные тексели в пределах `pad = 2` от валидных
   заполняются копированием ближайшего валидного (многоисточниковый BFS: очередь инициализируется
   валидными текселями в порядке индекса, обход 4-соседей, порядок фиксирован). Число итераций — 2.
   Это защищает билинейную фильтрацию на швах (Agent 05 §5.2, п. 5).
2. **Упаковка (skyline).** Чарты сортируются по `(height_luxels desc, area desc, surface_id asc,
   chart_id asc)`; для каждого ищется позиция на странице `page_size × page_size` (512×512) по
   силуэту (skyline) с учётом `pad`; если чарт не помещается — следующая страница; если страниц
   больше `max_pages` → `status = "budget_exceeded"`, код возврата 2, страницы **не пишутся**.
   `rect_uv` поверхности = `[x/W, y/H, (x+w)/W, (y+h)/H]` в UV страницы (как `SURF.lightmap_rect`).
3. **Overbright и кодирование.** `v = clamp(L(x) / overbright_scale, 0, 1)` (scale = 2.0);
   `c8 = min(255, floor(v · 255 + 0.5))`; `r5 = (c8_r·31 + 127)//255`, `g6 = (c8_g·63 + 127)//255`,
   `b5 = (c8_b·31 + 127)//255`; `u16 = (r5<<11) | (g6<<5) | b5`, запись LE. Дизеринг в лайтмапах
   **не применяется** (упорядоченный паттерн «плавает» при билинейной фильтрации на движущейся
   камере). В шейдере значение умножается обратно на `overbright_scale` (в `LMPI.overbright_scale_q8`
   = 512). Клиппинг > 2.0 — осознанная потеря «пересветов» (солнечные блики > 2.0 уходят в белый).
4. **Хеши.** `hash` страницы — xxHash64 (seed 0) её 524 288 байт; `pages_hash` — xxHash64
   конкатенации страниц в порядке `page_id`. `report_hash` — xxHash64 канонического JSON отчёта
   без `report_hash` (без timing-полей).

## 9. Детерминизм (одинаковые байты на платформах и потоках)

| Механизм | Реализация |
|---|---|
| Сиды | `unit_seed = splitmix64(source_hash ^ xxh64("bake:<source_hash>:<surface_id>:<tile_row>:<tile_col>"))`; патч-пары: `splitmix64(source_hash ^ xxh64("bake:pair:<i>:<j>"))` — не нужны (лучи детерминированы без RNG), RNG только для поворота Hammersley (PCG32, 24 бита) |
| Сэмплы | Hammersley base 2: `(k+0.5)/N` и `radical_inverse_2(k)` (целочисленная битовая перестановка, `k` — фиксированного размера), поворот — из `u32 >> 8`; порядок суммирования — по `k` возрастанию |
| Порядок вычислений | work-unit = тайл 16×16 люкселей внутри чарта; юниты сортируются по `(surface_id, chart_id, tile_row, tile_col)`; результаты пишутся в слот `unit_index`; слияние — один поток по возрастанию `unit_index`; патч-пары — по целевым `i` и внутренний цикл по `j` возрастанию |
| Плавающая точка | только `float`/`f32`, `double` — лишь в `detmath.c` (sin/cos); сборка с `-ffp-contract=off` (GCC/Clang) и `/fp:strict` (MSVC); на ARM — без FMA-контракции; никаких `-ffast-math`; `sqrtf` разрешён |
| Запрещённое | `rand()`, `srand()`, `time()`, `clock()`, `getenv()`, `qsort` с нестабильным Tie-break (своя сортировка с явным `(key, id)`), обход хеш-таблиц (только массивы) |
| Потоки | `jobs` 1…64 не влияет на байты: проверка `--jobs 1,2,4,8` → `pages_hash` совпадает |
| Сериализация | явные LE-функции `wr32le/wr64le`, паддинг нулями, `#pragma pack(1)` + `static_assert(sizeof/offsetof)` |
| Кэш | `lightmap_key = xxh64(input_hash ^ version_mtbake)`; попадание в кэш и пересчёт дают одинаковые страницы |

Тесты: `test_bake_jobs_1_2_4_8` (равные `pages_hash`), `test_bake_cross_platform` (Win x64 / Linux
x64 / Linux ARM64 на `example_level.json` → равные `pages_hash`), `test_bake_golden` (2 сцены ×
эталонный `pages_hash`), `test_bake_determinism_twice` (два запуска → `cmp` страниц = 0),
`test_bake_budget` (9-я страница → exit 2, каталог пуст), `test_bake_dilate` (тексели паддинга
заполнены, за пределами 2 — нет), `test_bake_overbright` (`L = 2.0` → `c8 = 255`; `L = 1.0` →
`c8 ≈ 128`; `L = 4.0` → клип 255), `test_bake_no_libm` (символы `sinf/cosf/expf/powf` не
импортируются из libm), `test_bake_detmath` (совпадение `mtb_sin/cos` с эталонными векторами).

## 10. Профили качества

| Параметр | fast | normal (по умолчанию) | high |
|---|---:|---:|---:|
| `samples_sun` | 8 | 16 | 32 |
| `samples_ao` (полусфера неба/AO) | 16 | 32 | 64 |
| `samples_hero` (top-патчей) | 0 (выкл.) | 64 | 128 |
| `hero_luxel_limit` | 0 | 30 000 | 30 000 |
| `bounce` | 1 | 1 | 1 |
| Лучей (сцена B) | 9,17 млн | 18,29 млн | 34,64 млн |
| Время, 1 ядро (оценка) | ≈6,0 с | ≈12,4 с | ≈23,0 с |
| Время, 4 ядра (оценка) | ≈2,1 с | ≈3,8 с | ≈7,0 с |
| Память | 45–60 МБ | 55–80 МБ | 60–90 МБ |

Профиль `fast` — для итераций агента (превью), `normal` — CI и релиз (`meta.build.lightmap_quality`),
`high` — ручная сборка «геройских» уровней (в CI-бюджет не входит).

## 11. Производительность: расчёт ≈12,4 с (сцена B)

Бюджет лучей на сцену B (300 000 люкселей; Agent 05 `perf_budget.md` §3):

| Статья | Формула | Лучей | Время при 0,65 мкс (1 ядро 2.4 ГГц) |
|---|---|---:|---:|
| Солнце (мягкая тень) | 300 000 × 16 | 4 800 000 | 3,12 с |
| Небо + AO | 300 000 × 32 | 9 600 000 | 6,24 с |
| Bounce patch-patch | 1 984·1 983/2 | 1 967 136 | 1,28 с |
| Bounce hero (top-64) | 30 000 × 64 | 1 920 000 | 1,25 с |
| **Итого лучей** | | **18 287 136** | **11,89 с** |
| Подготовка: загрузка + BVH (184k tris, SAH) | | — | 0,25–0,35 с |
| Растеризация чартов, патчи | | — | 0,10–0,15 с |
| Dilate + skyline + RGB565 + запись | | — | 0,10–0,15 с |
| **Полный бейк, 1 ядро** | | | **12,3–12,5 с ≈ 12,4 с** |

На 4 ядрах: параллельная часть 11,89 с при эффективности 80 % → 11,89/(4·0,8) = 3,72 с + 0,45 с
последовательной части ≈ **4,2 с**; при эффективности 90 % — **3,8 с**. Оценка для CI —
**3,8–4,2 с** (в таблицах `report.md` принято 3,8 с). Кэш по `lightmap_key` убирает бейк
целиком (повторная сборка без изменений света/геометрии — < 0,05 с на проверку ключа).

Почему не быстрее и не медленнее: 18,3 млн лучей — следствие 16/32 сэмплов на люксель при 300k
люкселей (75 % лучей) и плотности 8/м; снижение плотности до 4/м уменьшает люксели вчетверо
(бейк ≈ 3,3 с), но тени становятся 25-см «клеткой» (приемлемо для `fast`-профиля и дальних
зданий). На слабом CI-раннере (2 ядра, 2.0 ГГц) — 18–22 с на ядро-эквивалент: укладывается в
таймаут 60 с из риска Agent 05 (§9).

## 12. CLI `mtbake`

```
mtbake --scene out/race_ring/race_ring.mtbs --out out/race_ring/lightmaps \
       --quality normal --bounce 1 --jobs 4 --report out/race_ring/bake_report.json
```
| Аргумент | Обяз. | Описание |
|---|---|---|
| `--scene PATH` | да | входной `.mtbs` |
| `--out DIR` | да | каталог: `lm_index.json`, `page_000.bin`, … |
| `--quality fast\|normal\|high` | нет | переопределяет `settings.bake.quality` |
| `--bounce 0\|1\|2` | нет | переопределяет `lightmap.bounce` |
| `--jobs N` | нет | 1…64 (по умолчанию 1; `mtool` передаёт `--jobs`) |
| `--report PATH` | нет | путь `bake_report.json` (по умолчанию `<out>/bake_report.json`) |
| `--no-hero` | нет | отключить шаг 3 (быстрая отладка) |
| `--bench` | нет | прогнать только BVH/лучи N раз и вывести мкс/луч в stderr (не меняет выход) |

Коды возврата: 0 — успех; 1 — битый `.mtbs`/невалидные настройки (`MT-E-FORMAT`); 2 — страниц
больше `max_pages` или чарт не помещается в страницу (`MT-E-BUDGET`, `status = "budget_exceeded"`,
файлы не пишутся); 3 — io; 4 — internal.

`lightmaps/lm_index.json` (`mt_lm_index-1.0`, LMPI-совместимый):
```json
{
  "schema": "mt_lm_index-1.0", "format_version": "1.0",
  "level_id": "ridge_loop", "source_hash": "0x5d1c0a7e9b3f2401",
  "input_hash": "0x27ab9c04e1d35f88", "lightmap_key": "0x27ab9c04e1d35f88",
  "page_size": 512, "format": "rgb565", "overbright_scale_q8": 512,
  "pages_hash": "0x9e04c1b7…",
  "pages": [ { "page_id": 0, "file": "page_000.bin", "width": 512, "height": 512, "format": 0,
               "size_bytes": 524288, "hash": "0x6b2f…" } ],
  "surfaces": [ { "surface_id": 3, "mode": "bake", "page_id": 0, "rect_uv": [0.0, 0.0, 0.375, 0.5],
                  "rect_luxels": [0, 0, 192, 256], "luxels_per_meter": 8.0, "luxel_count": 32400 } ]
}
```
Соответствие `.mtlvl` (Agent 05): `pages[]` → секция `LMPI` (`page_id`, `width`, `height`,
`format = 0`, `data_offset`, `data_size`, `overbright_scale_q8 = 512`), `pages[i].file` → `LMPD`;
`surfaces[]` → `SURF.lightmap_page` и `SURF.lightmap_rect = rect_uv`. Если `mtlvl_build` линкует
`libmtbake.a` сам — он получает те же страницы из `mtb_result` (`mt_tools.h`) и обязан выдать
тот же `pages_hash`; расхождение ловится golden-тестом.

## 13. Риски и ограничения

| Ограничение | Следствие | Обход |
|---|---|---|
| Только 1 bounce по умолчанию | тёмные внутренние углы без переотражений | `bounce = 2` (×2 патч-лучей), ручная подсветка `ambient`; дешевле, чем 2M+ лучей на люксель |
| `hero` — top-64 патчей | хвост энергии < 2 % | для hero-поверхностей с зеркальными полами — `high` (128 патчей) |
| RGB565 + клиппинг > 2.0 | пересветы солнца «в белый» | `overbright_scale` до 4.0 в схеме (ценой точности теней ×2) |
| 8 страниц × 512² | не более ~2,1 млн люкселей с учётом pad | `luxels_per_meter` 8→6, `lightmap.mode = "vertex"` для мелких пропов, `max_pages` — нет (жёсткий лимит V-26) |
| 0,65 мкс/луч — оценка | на ARM/слабом CPU время выше | `--jobs`, кэш, профиль `fast`; замер `--bench` в CI-артефактах |
| Плавающая точка на разных компиляторах | риск расхождения | флаги строгой FP, только `f32`+`sqrtf`+`detmath`, cross-platform тест `pages_hash` |
