# Agent 09 — AI-Content Tooling & Procedural World Pipeline

**Модуль:** host-инструменты `tools/mtool/` (Python CLI), `tools/mtbake/` (C11), контракты ассетов.
**Владелец:** Agent 09. **Дата:** 2026-12-15. **Версия инструментов:** `mtool 1.0.0`, `mtbake 1.0.0`.
**Якоря:** `CONSTRAINTS.md`, `INTERFACES_BASELINE.md`, отчёт Agent 05 (`level_schema.json`,
`binary_format_mtlvl.md`, `perf_budget.md`). **Отклонений от baseline нет:** `mtool` и `mtbake` —
host-инструменты, в DAG модулей симуляции не входят и в рантайм-бинарь не линкуются.

## 1. Решение

Единая CLI-утилита `mtool` (Python 3.11+, stdlib + numpy) оркеструет весь контент-пайплайн
уровней; тяжёлый бейк лайтмапов — отдельный C11-бинарь `mtbake`, вызываемый `mtool`.
Все артефакты (уровень, меши, текстуры, лайтмапы, отчёты, реестр) детерминированы:
одинаковый вход → побайтово одинаковый выход, без timestamp и `rand()`.

| Критерий | Значение | Вердикт |
|---|---|---|
| Единая точка входа для ИИ-агента | `mtool <cmd>`: 9 подкоманд, 1 контракт exit codes 0–4 | принято |
| Язык CLI/генераторов | Python 3.11+, stdlib; numpy 2.1.x только для `gen-mesh`/`gen-texture`/`preview` | принято |
| Язык тяжёлого бейка | C11 (`mtbake`), пул потоков, фиксированное слияние | принято |
| Формат отчётов | JSON (`mt_validation_report-1.0`, `mt_bake_report-1.0`, …), схема в `tool_specs.md` | принято |
| Валидатор | обёртка над `mtlvl_validate` Agent 05: 43 проверки (V-01…V-12, V-20…V-41, G1…G9) | принято |
| Компилятор уровня | `mtlvl_build` Agent 05; `mtool bake-level` готовит меши/текстуры/лайтмапы и вызывает его | принято |
| Детерминизм тулинга | собственная `mtmath` (без libm-трансцендентных), PCG32+SplitMix64, сортировки, канонический JSON | принято |
| Версионирование ассетов | `assets/registry.json` + `assets.lock.json` с xxHash64-хешами, без времени | принято |
| Бюджеты | ≤250 draw calls, ≤150k tris/кадр, ≤400k tris/уровень, ≤8 страниц 512², пакет <100 МБ | принято |
| Время бейка | ≈12,4 с на 1 ядре 2.4 ГГц (расчёт в `lightmap_baker.md` §11), ≈3,8 с на 4 ядрах | принято |
| Внешние зависимости | 1 (numpy, BSD-3-Clause); PNG, xxHash64, JSON-schema-подмножество — свои, stdlib | принято |

## 2. Альтернативы

### 2.1 Среда исполнения CLI

| Вариант | Размер/установка | Старт | Лицензия | WASM/кроссплатф. | Зрелость для агентов | Вердикт |
|---|---|---|---|---|---|---|
| **Python 3.11 + stdlib (+numpy)** | Python 30–60 МБ; numpy wheel 16 МБ (распак. ~55 МБ) | ~35 мс | PSF-2.0 / BSD-3 | Win/Linux x64/ARM64 | высокая: JSON, struct, zlib из коробки; правки агента — секунды | **выбрано** |
| Node.js/TypeScript CLI | Node 22: 80–110 МБ; npm-зависимости для PNG/DXT | ~60 мс | MIT | да | средняя: числовые массивы и бинарная упаковка многословнее | нет |
| C17 везде (один бинарь) | 1–3 МБ, без рантайма | ~2 мс | MIT/GPL | да | низкая: строки/JSON/CLI-текст на C медленнее в разработке агентом | только `mtbake` |
| Rust CLI (serde+image) | 4–8 МБ статик | ~5 мс | MIT/Apache-2.0 | да | средняя, но +1 toolchain (cargo) в CI к CMake+C+Python+Emscripten | нет |
| Blender headless (bpy) | 300+ МБ | 1–3 с | GPL-3.0 | ограниченно | экспорт недетерминирован по умолчанию, GUI-ориентирован | нет |

Итог: Python для оркестрации и процедурных генераторов (быстрая итерация агента), C11 — только
там, где Python не укладывается в бюджет времени (трассировка лучей: 18,3 млн лучей × ~0,65 мкс).

### 2.2 Зависимости Python

| Зависимость | Нужна | Альтернатива | Решение |
|---|---|---|---|
| `numpy` 2.1.x (BSD-3-Clause, пин `requirements.lock`) | массивы пикселей/вершин, QEM, энкодер DXT1 | чистый Python на 512² — 20–60× медленнее (≈15–40 с на текстуру) | **взять** |
| `Pillow` | PNG I/O | свой `png.py` (zlib + struct, 8-bit RGB/RGBA/gray, non-interlaced, фильтр 0) — ~130 строк | не брать |
| `jsonschema` | V-01 | свой валидатор подмножества Draft 2020-12 (используемые ключи `level_schema.json`), fail-closed на неизвестном ключе | не брать |
| `scipy` | — | не требуется | не брать |
| `trimesh`/`open3d` | меши | свои генераторы под формат `.mtmesh`; импорт чужих мешей не нужен | не брать |
| `xxhash` (pip) | хеши | свой `xxh64.py` (80 строк, эталонные тест-векторы) + C-версия в `mtbake` | не брать |

## 3. Архитектура модуля

```mermaid
flowchart LR
    subgraph CLI["tools/mtool (Python 3.11)"]
        M[mtool.py<br/>CLI, exit codes 0-4]
        V[validate_cmd<br/>schema + mtlvl_validate]
        GL[genlevel_cmd<br/>шаблоны уровней]
        GM[meshgen_cmd<br/>gate/flag/obstacle/terrain/kit]
        GT[texgen_cmd<br/>brick/concrete/.../DXT1]
        BL[bakelevel_cmd<br/>оркестратор + кэш]
        BLM[bake_cmd<br/>подготовка .mtbs]
        PV[preview_cmd<br/>rr_ref или map]
        RG[registry_cmd<br/>хеши, lock, verify]
        DF[diff_cmd<br/>JSON / .mtlvl]
    end
    subgraph CORE["tools/mtool/lib"]
        MATH[mtmath.py<br/>det sin/cos/atan2 + PCG32]
        NOISE[noise.py<br/>toroidal value/fBm]
        PNG[png.py<br/>writer/reader]
        XXH[xxh64.py]
        CANON[canon.py<br/>канонический JSON]
        MESH[mesh/*: uv, lod_qem, mtmesh]
        TEX[texture/*: palette, bayer, dxt1, mttex]
    end
    subgraph EXT["C11 host-бинарники"]
        MTB[mtbake<br/>BVH, тени, bounce, AO, RGB565]
        VAL[mtlvl_validate<br/>43 проверки, Agent 05]
        BLD[mtlvl_build<br/>.mtlvl, Agent 05]
        REF[mt_ref_render<br/>rr_ref CPU, Agent 05]
    end
    M --> V & GL & GM & GT & BL & BLM & PV & RG & DF
    V --> VAL
    BL --> GM & GT & BLM & BLD & VAL
    BLM --> MTB
    PV --> REF
    GM --> MESH & MATH & NOISE & CANON
    GT --> TEX & NOISE & PNG
    MESH & TEX --> XXH & CANON
    RG --> XXH & CANON
    DF --> XXH & CANON
```

Границы владения: Agent 05 владеет `level_schema.json`, `.mtlvl`, `mtlvl_validate`, `mtlvl_build`,
`rr_ref`; Agent 09 владеет `tools/mtool/`, `tools/mtbake/`, форматами `.mtmesh`, `.mttex`, `.mtbs`,
`lightmaps/lm_index.json`, реестром и всеми отчётами `mtool`. Связь — только через CLI-контракт
(`tool_specs.md` §2) и файлы, без линковки Python в игровой бинарь.

### 3.2 Пайплайн ИИ-агента (spec → generate → validate → preview → iterate → commit)

```mermaid
stateDiagram-v2
    [*] --> Spec: шаблон + промпт
    Spec --> Generate: mtool gen-level / gen-mesh / gen-texture
    Generate --> Validate: mtool validate (JSON-отчёт, exit 0/1/2)
    Validate --> Generate: exit 1 или 2 — правка JSON по issues[].fix_hint
    Validate --> Preview: exit 0
    Preview --> Iterate: PNG карты/рендер, визуальная проверка
    Iterate --> Generate: правки компоновки, сидов, материалов
    Iterate --> Commit: критерии приёмки выполнены
    Commit --> [*]: registry update/verify, bake-level, детерминизм-хеш
```

1. **Spec** — агент берёт шаблон (`race_ring`, `bando`, `freestyle_spot`) и промпт-шаблон из
   `ai_agent_workflow.md` §2; фиксирует `meta.id`, `seed`, бюджет сцены.
2. **Generate** — `mtool gen-level --template … --seed N` пишет `level.json` и описания
   `gen/*.gen.json`; `mtool gen-mesh --all` / `mtool gen-texture --all` создают `.mtmesh`/`.mttex`.
3. **Validate** — `mtool validate levels/<id>/level.json --report out/validation_report.json`:
   exit 0 — ок; 1 — правила/схема; 2 — бюджет. Агент читает `issues[]` (код, путь, measured/limit,
   `fix_hint`) и правит JSON, а не бинарь.
4. **Preview** — `mtool preview … --out preview.png`: карта сверху (всегда, без GPU) или
   `rr_ref`-рендер с выбранной камеры; PNG без timestamp, воспроизводим.
5. **Iterate** — цикл 3–4 до нуля ошибок и приемлемой картинки; предупреждения (warnings) — на
   усмотрение, при `--strict` тоже блокируют.
6. **Commit** — `mtool registry update && mtool registry verify --lock`,
   `mtool bake-level … --out levels/<id>/<id>.mtlvl`, повторный `validate`, проверка двух прогонов
   (`--check-determinism`), коммит JSON + gen-описаний + `.mtlvl` с хешами в сообщении.

## 4. API-контракт

Основной контракт для агентов — CLI (`tool_specs.md`). C-ABI нужен только для стыка `mtbake`
и `mtlvl_build` (бейк как библиотека) и для общих кодов возврата.

```c
/* include/mt_api/mt_tools.h — host-side tooling ABI (mtbake core + shared exit codes).
 * Owner: Agent 09. Host tools ONLY: never included by core_*, fc_sitl, render_retro,
 * mt_app; not part of the runtime module DAG (CONSTRAINTS §5). */
#ifndef MT_TOOLS_H
#define MT_TOOLS_H
#include <stdint.h>
#include <stddef.h>

#define MT_TOOLS_VERSION 0x00010000u /* 1.0: major<<16 | minor<<8 */

/* Exit codes shared by mtool and every C tool it invokes (tool_specs.md §1).
 * thread: any. deterministic: n/a. */
typedef enum {
    MT_TOOL_OK        = 0, /* success (validate: 0 errors; warnings allowed) */
    MT_TOOL_EVALID    = 1, /* schema/rule/integrity failure; diff --check changed */
    MT_TOOL_EBUDGET   = 2, /* hard budget exceeded (RR_ERR_BUDGET class) */
    MT_TOOL_EIO       = 3, /* file, toolchain, subprocess IO failure */
    MT_TOOL_EINTERNAL = 4  /* bug, violated invariant, unsupported format version */
} mt_tool_status;

/* ---- Deterministic lightmap baker core (mtbake) ---- */
typedef struct mtb_ctx mtb_ctx; /* immutable scene: triangles, materials, charts, emitters.
                                 * owns: all scene memory; freed by mtb_ctx_free().
                                 * thread: read-only from all workers after mtb_scene_load(). */

typedef struct {
    uint64_t master_seed;      /* = source_hash; streams via SplitMix64 (CONSTRAINTS R5) */
    uint32_t page_size;        /* 512 (256..2048, power of two) */
    uint32_t max_pages;        /* <= 8 in v1; exceeding => MT_TOOL_EBUDGET, no pages written */
    uint32_t samples_sun;      /* 16 normal, 8 fast, 32 high */
    uint32_t samples_ao;       /* 32 normal, 16 fast, 64 high */
    uint32_t samples_hero;     /* 64: exact bounce for hero surfaces */
    uint32_t bounce;           /* 0..2 (level default 1) */
    uint32_t patch_size_cm;    /* 100 => 1 m^2 radiosity patches */
    float    ao_radius_m;      /* 2.0 */
    float    overbright_scale; /* 2.0: stored_q = quantize(clamp(L / scale, 0, 1)) */
    uint32_t jobs;             /* 1..64; output bytes are identical for any jobs value */
    uint32_t flags;            /* bit0 AO on sky ambient; bit1 hero exact bounce; rest 0 */
    uint32_t reserved[6];      /* must be 0; future fields, serialized explicitly */
} mtb_settings;

typedef struct {
    float   *luxels;           /* owns: total_luxels * 3 f32, linear radiance (pre-overbright) */
    uint64_t total_luxels;
    uint64_t rays_traced;      /* diagnostic; not part of any hash */
    uint32_t pages_used;
    uint8_t *pages_rgb565;     /* owns: pages_used * page_size^2 * 2 bytes, LE, page_id order */
    char    *layout_json;      /* owns: UTF-8 NUL-terminated, LMPI-compatible rect layout */
    size_t   layout_json_len;
    uint64_t pages_hash;       /* xxHash64 seed 0 over pages_rgb565, page_id ascending */
} mtb_result;

/* Loads a .mtbs bake scene; validates header/sections/hashes.
 * thread: caller. owns: allocates *out, free with mtb_ctx_free.
 * deterministic: yes (no time/rand/getenv). returns MT_TOOL_EVALID on bad input. */
mt_tool_status mtb_scene_load(const uint8_t *mtbs, size_t size, mtb_ctx **out);
void           mtb_ctx_free(mtb_ctx *ctx);

/* Runs the full bake: direct sun+sky, AO, 1-bounce radiosity, dilate(2), RGB565 pages.
 * thread: internally spawns `jobs` workers; fixed merge order by work-unit index.
 * deterministic: byte-identical output for any jobs value and on all platforms
 * (f32 ops, -ffp-contract=off, no FMA, det sin/cos only; no libm transcendentals).
 * owns: fills *out (caller frees via mtb_result_free); on MT_TOOL_EBUDGET *out is zeroed. */
mt_tool_status mtb_bake(const mtb_ctx *ctx, const mtb_settings *s, mtb_result *out);
void           mtb_result_free(mtb_result *r);

/* xxHash64 (same algorithm as R10 / level compiler), seed 0, LE bytes. thread: any. */
uint64_t mt_tool_xxh64(const void *data, size_t len, uint64_t seed);
#endif /* MT_TOOLS_H */
```

Владение и потоки: CLI-процессы stateless, всё состояние — в файлах; `mtbake` — единственный
многопоточный компонент, результат не зависит от расписания потоков (слияние по индексу
work-unit, `lightmap_baker.md` §10). Ошибки: коды 0–4; текст — в stderr, машиночитаемо — в JSON.

| Подкоманда | Вход | Выход | Ключевые коды |
|---|---|---|---|
| `validate` | `level.json` | `validation_report.json` | 0 / 1 / 2 |
| `gen-level` | шаблон + seed + params | `level.json`, `gen/*.gen.json`, отчёт | 0 / 1 / 3 |
| `gen-mesh` | `*.gen.json` | `*.mtmesh` + `*.manifest.json` | 0 / 1 / 2 / 3 |
| `gen-texture` | `*.gen.json` | `*.png`, `*.mttex` + манифест | 0 / 1 / 3 |
| `bake-lightmaps` | `level.json` + меши | `lightmaps/lm_index.json`, `page_*.bin`, `bake_report.json` | 0 / 1 / 2 / 3 |
| `bake-level` | `level.json` | `.mtlvl`, отчёты, опц. PNG | 0 / 1 / 2 / 3 / 4 |
| `preview` | JSON или `.mtlvl`, камера | PNG + `preview.json` | 0 / 1 / 3 |
| `registry` | `assets/registry.json` | `registry.json`, `assets.lock.json` | 0 / 1 / 3 |
| `diff` | два JSON или два `.mtlvl` | `mt_diff_report-1.0` | 0 / 1(`--check`) / 3 |

## 5. Математика и алгоритмы

**Детерминированная математика (`mtmath.py`).** Байт-влияющие пути не используют `math.sin/cos/
exp/pow/atan2` (разные libm на платформах дают расхождение в последнем ulp). Свои реализации
double-precision: range reduction по Коди–Уэйту, полиномы Чебышёва/Тейлора (sin/cos — до x⁹/8,
atan2 — до x⁷/9, exp — 2^k·P(r)), только `+ - * /`, сравнения, `sqrt` (IEEE-exact). CI-тест
`test_no_libm` сканирует AST пакета и запрещает вызовы трансцендентных `math.*` в модулях,
влияющих на байты. Результаты геометрии квантуются к `f32` (round-to-nearest-even) перед
сериализацией; контрольные суммы считаются по уже квантованным буферам.

**RNG и потоки.** `stream_key = xxh64(utf8("mesh:<id>:frame"))`, `seed_obj = splitmix64(master_seed
^ stream_key)`, `PCG32(initstate=seed_obj, initseq=splitmix64(seed_obj ^ 0x9E3779B97F4A7C15))`;
`f32 = (u32 >> 8) · 2⁻²⁴`. Каждая подсистема (грань, LOD, октава шума, патч, work-unit бейка)
имеет свой поток, выведенный из пути и master seed, — порядок вызова не влияет.

**Шум.** Toroidal value noise: `h(i,j) = xxh64(seed ^ i·0x9E3779B1 ^ j·0x85EBCA77) >> 8`,
`fade(t)=t³(t(6t−15)+10)`, билинейная интерполяция; fBm: `Σ gain^o · noise(f0·2^o·u) / Σ gain^o`
(по умолчанию `gain=0.5`, `octaves=5`). Частоты целые и делят период → бесшовность по обеим осям.
Детально: `procedural_textures.md` §6, `procedural_meshes.md` §7.

**Упрощение LOD (QEM).** Для каждой вершины `Q_v = Σ_{f∋v} w_f · K_{p_f}`, `K_p = p·pᵀ`,
`p=(a,b,c,d)` — плоскость грани (Garland–Heckbert). Стоимость ребра `(v0,v1)`:
`cost = min(vᵀQv)` по `Q = Q_v0 + Q_v1` (оптимум — решение 3×3, иначе лучший из концов); рёбра на
границе UV-швов и открытые рёбра получают добавочную плоскость перпендикулярно ребру с весом 4
и не схлопываются «через шов». Рёбра с `dot(n_old, n_new) < 0.5` отклоняются. Очередь с ключом
`(cost_q48, edge_id)` — tie-break детерминирован. Цели: L1 — 40 % треугольников L0, L2 — 15 %.

**DXT1 (BC1).** Блок 4×4 → 2 endpoints RGB565 + 32 бита индексов; 8 байт/блок. Кандидат A —
min/max по каналу с inset 1/16; кандидат B — уточнение средними по группам; выбирается меньший
SSE (tie → A), `c0 > c1` (16-бит сравнение), иначе обмен/сдвиг. Оценка качества:
`PSNR = 10·log10(255² / MSE)` по нашему эталонному декодеру (`procedural_textures.md` §8).

**Лайтмапы.** 8 люкселей/м (люксель 12,5 см), `W = ceil((max_u−min_u)/s)+1+2·pad`, `pad=2`;
упаковка skyline по `(height desc, area desc, surface_id asc)`. Прямой свет + небо + AO + 1 bounce
(патчи 1 м², иерархия Agent 05 §5.2), `overbright_scale=2.0`, страницы 512² RGB565. Полный расчёт
и бюджет лучей — `lightmap_baker.md` §5–§9, §11.

## 6. Данные и форматы

**Канонический JSON** (для `source_hash` и `*_hash`): UTF-8 без BOM, ключи отсортированы, без
пробелов `(",", ":")`, `ensure_ascii=false`, float через `%.9g`, NaN/Inf запрещены, LF. Это та же
канонизация, что в `binary_format_mtlvl.md` §5; `mtool` проверяется тест-вектором на
`example_level.json` (совпадение `source_hash` с `mtlvl_build`). Файлы на диске — pretty-print
с 2 пробелами, `sort_keys=true`, завершающий LF.

| Артефакт | Формат | Владелец | Хеш в реестре |
|---|---|---|---|
| `level.json` | `level_schema.json` 1.0 | Agent 05 (схема), агент-дизайнер (контент) | `source_hash` (канон. JSON) |
| `*.gen.json` (меш) | `mt_meshgen-1.0`, `procedural_meshes.md` §13 | Agent 09 | `spec_hash` |
| `*.gen.json` (текстура) | `mt_texgen-1.0`, `procedural_textures.md` §11 | Agent 09 | `spec_hash` |
| `*.mtmesh` | бинарь v1: header 64 Б, LOD-таблица, VERT 32 Б/верш., INDX u16, трейлер xxHash64 | Agent 09 | канон. содержимое + файл |
| `*.mttex` | бинарь: header + мип-цепочка (dxt1/rgb565/rgba8/r8) | Agent 09 | по декодированным мипам |
| `materials/*.mat.json` | `mt_matdef-1.0` (`mat://` → diffuse/detail/uv_scale/флаги) | Agent 09 | канон. JSON |
| `lightmaps/lm_index.json` + `page_NNN.bin` | LMPI-совместимый индекс + сырые RGB565 512² | Agent 09 (`mtbake`) | `pages_hash` |
| `validation_report.json` | `mt_validation_report-1.0` (`tool_specs.md` §6) | Agent 09 | `report_hash` |
| `bake_report.json` | `mt_bake_report-1.0` (`tool_specs.md` §7) | Agent 09 | `report_hash` |
| `*.manifest.json` | `mt_mesh_manifest-1.0` / `mt_texture_manifest-1.0` | Agent 09 | `report_hash` |
| `assets/registry.json`, `assets.lock.json` | `mt_registry-1.0` / `mt_registry_lock-1.0` | Agent 09 | `registry_hash` |
| `*.mtlvl` | `binary_format_mtlvl.md` v1 | Agent 05 | `content_hash`, `source_hash` |

**Совместимость с Agent 05.** (1) Схема уровня не меняется: `materials/*.mat.json` и `gen/*.gen.json`
— вспомогательные файлы тулинга, на которые ссылаются `resource_ref` (`mat://`, `mesh://`,
`tex://`). (2) `gen-mesh` выдаёт `uv1` в чартах (0…1 на чарт) и границы чартов в метрах;
окончательную привязку к сетке люкселей и упаковку в страницы делает компилятор (Agent 05 §5.2),
который вправе пересчитать развёртку, если `uv1` нет. (3) Отчёт валидатора расширяет запись
Agent 05 `{code, severity, path, message, measured, limit}` аддитивными полями `category`,
`unit`, `fix_hint`; потребители, читающие только шесть базовых полей, не ломаются. (4) Коды
проверок: 43 = V-01…V-12 (12) + V-20…V-41 (22) + G1…G9 (9); V-13…V-19 зарезервированы.

**Реестр ассетов.** `assets/registry.json`: `schema: mt_registry-1.0`, записи отсортированы по
`asset_id`; поля записи: `asset_id`, `kind`, `path`, `format`, `hash` (канон. содержимое),
`file_hash` (сырые байты), `size_bytes`, `source{spec, spec_hash, generator, seed, tool_version}`,
`deps[]` (отсортированы), `license` (только `CC0-1.0`/`proprietary`-совместимые процедурные),
`stats`, `used_by[]`. Времени и дат в реестре нет. `assets.lock.json` — срез для CI
(`asset_id, path, hash, size_bytes, license`), обновляется только явной командой
`mtool registry lock`; расхождение `verify` → exit 1.

**Версионирование.** `format_version` каждого JSON-артефакта и `version` бинарей; инструмент
принимает текущую мажорную и предыдущую минорную версию, иначе exit 4. Изменение алгоритма
генератора = `generator: "meshgen/gate@2"` + пересъёмка golden-хешей в PR. `.mtlvl` версионирует
Agent 05 по `binary_format_mtlvl.md` §8.

## 7. Производительность

| Операция | Объём | Время (оценка) | Примечание |
|---|---|---:|---|
| `validate` (уровень) | JSON ~40–120 КБ + 43 проверки C | 0,15 с Python + ~0,6 с C (2 с на 3 уровня) | Agent 05: `lvl-validate` 2 с |
| `gen-mesh` (6 ворот + 20 пропов + террейн) | ~30 мешей, 25–60 тыс. tris | 1,5–3 с | numpy-векторизация QEM |
| `gen-texture` | 512² DXT1 + мипы | 0,5–1,2 с/текстура | энкодер ~16 384 блока × 2 кандидата |
| `bake-lightmaps` (render_retro сцена B) | 300k люкселей, 18,3 млн лучей | ≈12,4 с (1 ядро) / ≈3,8 с (4 ядра) | расчёт: `lightmap_baker.md` §11 |
| `bake-level` cold / warm cache | validate + gen + bake + `mtlvl_build` | 18–25 с / 3–5 с | кэш по `lightmap_key` |
| `preview --renderer map` | 640×360 | 0,3–0,8 с | чистый Python/numpy, без GPU |
| `preview --renderer ref` | 640×360 `rr_ref` | ~1 с/кадр | Agent 05 `rr_ref` |
| `registry verify` | 100–300 записей | 0,2–0,8 с | xxHash64 |
| Память `mtbake` | BVH 0,18–0,4 млн tris + 300k люкселей + 2–4 страницы | 40–90 МБ | арены, без malloc в горячем цикле |

**CI-интеграция (для Agent 08).** Python 3.11 + `pip install -r tools/mtool/requirements.lock`;
C-инструменты собираются CMake-целью `mt_tools` (`mtbake`, `mtlvl_build`, `mtlvl_validate`,
`mt_ref_render`) в `build/<preset>/tools/`; `MTOOL_TOOLCHAIN_DIR` указывает на него. Кэш бейка:
`~/.cache/mtool/bake` с ключом `lightmap_key = xxh64(bake-входы + версия mtbake)`.

```yaml
# фрагмент для ci/github-actions.yml (Agent 08)
- name: mtool content gate
  run: |
    python -m pip install -r tools/mtool/requirements.lock
    python tools/mtool/mtool.py registry verify --lock assets/registry.json assets.lock.json
    python tools/mtool/mtool.py validate levels/race_ring/level.json --report out/validation_race_ring.json
    python tools/mtool/mtool.py validate levels/bando/level.json    --report out/validation_bando.json
    python tools/mtool/mtool.py validate levels/freestyle_spot/level.json --report out/validation_freestyle.json
- name: mtool determinism + build
  run: |
    python tools/mtool/mtool.py bake-level levels/race_ring/level.json --out out/a/race_ring.mtlvl --check-determinism
    cmp out/a/race_ring.mtlvl out/b/race_ring.mtlvl   # (bake-level --check-determinism пишет оба)
- name: size budget
  run: python tools/ci/check_size.py --package dist/package --max-mb 100
```

Джобы: `content-registry` (сек, блокирует), `lvl-validate` (сек, блокирует), `lvl-determinism`
(30–90 с cold, <10 с с кэшем, блокирует), `preview-golden` (Agent 05 `rr_ref`, 8 с, блокирует),
`texture-psnr` (порог PSNR ≥ 30 дБ для DXT1-текстур, блокирует). Бюджеты компилятора: tris
уровня ≤ 400 000 (V-23), tris в кадре ≤ 150 000 (V-24), draw calls ≤ 250 (V-25), страницы
лайтмапов ≤ 8 (V-26), текстуры ≤ 64 МБ (V-27), геометрия ≤ 24 МБ (V-28), вершины в меше ≤ 60 000
(V-29), динамические пропы ≤ 24 (V-30), VRAM ≤ 96 МБ (V-41); превышение → exit 2 и `.mtlvl`
не пишется (`RR_ERR_BUDGET`). Пакет < 100 МБ (C6) — `check_size.py` Agent 08.

## 8. Детерминизм

| Что влияет на байты | Как обеспечено | Тест |
|---|---|---|
| Генерация чисел | PCG32+SplitMix64 от `master_seed`, потоки по строковому пути | `test_rng_vectors` |
| Тригонометрия/шум | своя `mtmath` (double, только +−*/√), без libm; целочисленный hash для шума | `test_no_libm` (AST-скан) |
| Float-арифметика | numpy: только elementwise-операции, без BLAS/`@`/`np.dot`; суммы — фиксированный порядок; квантование в `f32` перед экспортом | `test_numpy_no_blas` |
| Порядок обхода | все коллекции сортируются по id/ключу; `set`/`dict` не итерируются без сортировки; `hash()` запрещён в сериализуемых путях | `test_sort_stability` |
| Время/окружение | нет `time()`, `datetime`, `random`, `os.urandom`, `getenv` в генерирующих модулях; PNG без `tIME`; отчёты без timestamp и абсолютных путей | `test_no_time_env` |
| JSON | канонизация: сортировка ключей, `%.9g`, LF, без BOM | `test_canonical_vector` (сверка с `mtlvl_build`) |
| Сборка C | `mtbake`: `-ffp-contract=off -fno-fast-math`, MSVC `/fp:strict`, без `-march=native`/FMA; LE-сериализация; фиксированное слияние тайлов | `test_bake_jobs_1_2_4_8` |
| Кэш бейка | ключ — хеш входов и версии; одинаковые страницы при попадании и промахе | `test_bake_cache_parity` |
| Платформы | Win x64, Linux x64, Linux ARM64: одинаковые хеши ассетов/уровней | `test_cross_platform_hashes` |

Инвариант: `mtool gen-mesh` ×2, `gen-texture` ×2, `bake-level` ×2 в разные каталоги → `cmp` = 0;
`bake-level --check-determinism` проваливается с exit 4 (внутренняя ошибка детерминизма), если
хеши разошлись. Исключение — `--timing` (диагностика в stderr, в артефакты не попадает).

## 9. Риски

| Риск | Вероятность | Влияние | Смягчение |
|---|---|---|---|
| Расхождение `source_hash` Python ↔ C-компилятор | средняя | ложные падения CI, блокировка merge | единая канонизация `canon.py`, тест-вектор на `example_level.json`, сверка в `bake-level` |
| Разные версии numpy дают разные биты | средняя | недетерминизм между машинами | пин `requirements.lock` (numpy 2.1.x), хеш-гейт в CI, запрет BLAS-редукций |
| `mtbake` медленнее 60 с на слабом CI | средняя | долгий CI | кэш по `lightmap_key`, профиль `fast` (×0,45 лучей), `--jobs` |
| Лайтмапы не влезают в 8 страниц (сцена C) | средняя | exit 2, уровень не собирается | `max_pages`, `luxels_per_meter` 8→6, `lightmap.mode: "vertex"` для мелких пропов |
| QEM ломает UV-швы/силуэты ворот | средняя | визуальный брак в L0/L1 | блокировка швов, `screen_min_px`, golden-превью, ручной `% сохранения` в спеке |
| DXT1-энкодер даёт хуже 30 дБ на мелком тексте | низкая | «мыло» на разметке | режим `quality: "refine2"` (2 итерации), порог PSNR в CI, PNG-фолбэк для UI/OSD |
| Агент правит `.mtlvl`/бинарники руками | низкая | рассинхрон исходник↔бинарь | `--check-source` в CI, `.gitattributes` (бинарь не мержится вручную), `mtool diff` |
| Нехватка места в пакете < 100 МБ | средняя | C6 fail | ≤ 15–20 уровней по 1,5–5 МБ, DXT1 внутри `TEXD`, `check_size.py` в CI |
| Чужие ассеты с неясной лицензией | низкая | юридический риск | генераторы только процедурные; `license` в реестре, allowlist `CC0-1.0` |
| Python-путь и C-путь дают разные байты | низкая | скрытый nondeterminism | C используется только там, где Python не участвует в тех же байтах; паритетные тесты |

## 10. План работ

| Этап | Содержание | Готово, когда | Дней |
|---|---|---|---:|
| 1 | Каркас `mtool`: парсер CLI, exit codes 0–4, `canon.py`, `xxh64.py`, `png.py`, `mtmath.py`, `noise.py` | unit-тесты хешей/канона/PNG/mtmath, `mtool --version` | 3 |
| 2 | `validate`, `diff`, `registry` (обёртка над `mtlvl_validate`, схемы отчётов) | `example_level.json` → отчёт, `registry verify` на 20 ассетах | 3 |
| 3 | `gen-texture`: brick/concrete/metal/grass/ground/wood/flag/markings, квантование, DXT1, `.mttex`, атласы | 8 текстур 256²/512², PSNR ≥ 30 дБ, `cmp` двух прогонов | 5 |
| 4 | `gen-mesh`: gate (4 формы), флаги/баннеры, препятствия, terrain, building kit, UV/UV1, QEM-LOD, `.mtmesh` | 6 ворот + 20 пропов + террейн, бюджеты L0/L1/L2 соблюдены | 8 |
| 5 | `mtbake` (C11): BVH, direct, bounce, AO, dilate, RGB565, пул потоков, `.mtbs`, `bake_report.json` | сцена B: ≈12,4 с (1 ядро), страницы совпадают при jobs 1/2/4/8 | 7 |
| 6 | `bake-lightmaps`, `bake-level`, кэш, `preview` (map + `rr_ref`), `gen-level` и 3 шаблона | `bake-level` собирает race_ring end-to-end, 2 прогона = `cmp` | 5 |
| 7 | `ai_agent_workflow.md`: промпт-шаблон, таблица ошибок, чек-лист; CI-джобы с Agent 08 | агент-имитация проходит цикл spec→commit без ручных правок бинарей | 2 |
| **Итого** | | | **33** |

## 11. Источники

Проверенное:

* `CONSTRAINTS.md`, `INTERFACES_BASELINE.md` (этот репозиторий) — C1–C10, R1–R15, бюджеты, DAG.
* Agent 05: `level_schema.json` (Draft 2020-12, `format_version` 1.0), `binary_format_mtlvl.md`
  (§5 канонизация, §7 детерминизм, §8 версионирование), `perf_budget.md` (§3 сцены, §8 бюджеты
  компиляции), `report.md` §5.2 (лайтмапы, 1 bounce, ≈12 с), §5.4 (LOD по экранному радиусу),
  §6.5 (43 проверки: V-01…V-12, V-20…V-41, G1…G9), §8.2 (CI-уровни).
* Agent 01: `repo_layout.md` — дерево `tools/`, `assets/baked/*.mttex|*.mtmesh`, `third_party/xxhash`,
  Python в `tools/`; `agent_workflow.md` — владение `tools/`.
* Спецификация BC1/DXT1 (S3TC): 8 байт/блок 4×4, 2 цвета RGB565 + 2-битные индексы; формула
  интерполяции 2/3 и 1/3.
* QEM: Garland, Heckbert, «Surface Simplification Using Quadric Error Metrics», SIGGRAPH 1997.
* xxHash64, версия 0.8.x (BSD-2-Clause), эталонные тест-векторы `XXH64("", 0) = 0xEF46DB3751D8E999`.
* PNG (ISO/IEC 15948), zlib RFC 1950; Bayer ordered dithering 4×4 (классическая матрица).
* JSON Schema Draft 2020-12 (ключевое слово `$defs`, `allOf`, `if/then`).

Не проверено (помечено как оценка):

* времена `gen-mesh`/`gen-texture`/`preview` — оценки по числу операций, замер после реализации;
* 0,65 мкс на луч BVH (0,8 мкс у Agent 05) — оценка для 180k треугольников, уточняется замером
  `mtbake --bench`;
* PSNR 32–40 дБ для DXT1 — типовой диапазон, в отчёте `gen-texture` считается фактический;
* скорость `rr_ref` (~1 с/кадр 640×360) — оценка по Agent 05 (§8.2, 9 кадров ≈ 8 с).
