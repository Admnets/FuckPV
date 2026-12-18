# Атлас IBM Plex Sans — происхождение, лицензия, генерация v2.1 (9 strikes, 8–48 px) и хеши

## 1. Исходный шрифт (в репозиторий не коммитится)

| Параметр | Значение |
|---|---|
| Семейство / начертание | IBM Plex Sans Regular |
| Лицензия | SIL Open Font License 1.1 (текст: `atlas/OFL-IBM-Plex.txt`) |
| Copyright | Copyright © 2017 IBM Corp. with Reserved Font Name "Plex" |
| URL загрузки | `https://raw.githubusercontent.com/IBM/plex/bc6a7e4b37634eb79785d59781893db63ee3edcb/packages/plex-sans/fonts/complete/ttf/IBMPlexSans-Regular.ttf` |
| Репозиторий, коммит | `IBM/plex` @ `bc6a7e4b37634eb79785d59781893db63ee3edcb` (2026-11-12) |
| Релиз (GitHub API) | `@ibm/plex-sans@1.3.6`, published 2026-11-18 |
| Дата обращения | 2026-12-18 |
| Размер TTF | 207 768 байт (проверено при перегенерации 2026-12-18) |
| SHA-256 TTF | `b47ebd72b5ce53b60f909033ff84d6fc12358cc147e2981f8c321ad3f36246b6` (совпал) |

TTF в репозиторий не коммитился и при перегенерации скачивался во временный каталог вне
репозитория; в дистрибутив попадают только производные растровые атласы и текст лицензии.
В `assets/ui/` (зона T-074) эти артефакты будут перенесены/упакованы реализацией; здесь лежат
эталонные файлы для приёмки.

## 2. Воспроизведение генерации (v2.1 — grayscale AA + хинтинг + 9 strikes, 8–48 px)

Требования среды: Windows PowerShell 5.1 + .NET `System.Drawing` (GDI+) и Python 3 (только
stdlib для `finalize_atlas.py`). Новых зависимостей в проект не добавляется.

```powershell
# 1) TTF скачать во временный каталог ВНЕ репозитория (URL выше), сверить SHA-256, затем:
powershell -NoProfile -ExecutionPolicy Bypass -File atlas/generate_atlas.ps1 `
  -TtfPath C:\Temp\IBMPlexSans-Regular.ttf -OutDir atlas
# 2) finalize_atlas.py запускается скриптом автоматически (или вручную):
python atlas/finalize_atlas.py atlas
# 3) проверка покрытия/атласов/правил:
python atlas/verify_coverage.py
```

При перегенерации 2026-12-18 (раунд 2 ревью PO) TTF не перекачивался: использована копия
`C:\Users\Kot\AppData\Local\Temp\gigatool\ui06\IBMPlexSans-Regular.ttf` (207 768 Б, SHA-256
`b47ebd72b5ce53b60f909033ff84d6fc12358cc147e2981f8c321ad3f36246b6` — совпал), полный цикл
9 страйков занял **18,4 с** (PowerShell 5.1).

Параметры растеризации (`generate_atlas.ps1` v2.1):
- **9 хинтованных strikes** из одного TTF (`GraphicsUnit.Pixel`): базовые 5 (v2) — `ui_font_xs`
  8 px, `ui_font_small` 12 px, `ui_font` 16 px, `ui_font_small_lg` 18 px, `ui_font_lg` 24 px;
  добавлены для больших разрешений (2×/3×): `ui_font_2x` 32 px, `ui_font_small_2x` 24 px,
  `ui_font_3x` 48 px, `ui_font_small_3x` 36 px. Соответствие `ui_ui_scale` (`strike_tiers`):
  ≤0.75 → `xs`/`xs`, ≤1.25 → `font`/`small`, ≤1.75 → `lg`/`small_lg`, ≤2.5 → `2x`/`small_2x`,
  иначе → `3x`/`small_3x`. В макетах страйк выбирается ближайшим по `size_px` из роли
  body/small: 640×360 (0.5×) → 8/8, 1280×720 (1.0×) → 16/12, 1920×1080 (1.5×) → 24/18,
  2560×1440 (2.0×) → 32/24, 3840×2160 (3.0×) → 48/36 px.
- **Сглаживание и хинтинг:** `TextRenderingHint = AntiAliasGridFit` — grayscale-антиалиасинг
  (coverage 0..255, R8, 1 байт/пиксель) с хинтингом GDI+ (pre-baked hinted strike). Монохром
  0/255 и порог не используются.
- **Вспомогательный холст:** `max(48, size*2 + 8)` px (для 48 px — 104×104), чтобы выносные и
  диакритика больших кеглей не обрезались при измерении bbox.
- **Ячейки по фактическим границам:** для каждого strike рендерятся все 191 глиф на чёрный
  фон, измеряются глобальные границы ink относительно пера (`minX..maxX`, `minY..maxY`);
  `origin_x = 1 - minX`, `origin_y = 1 - minY`; `cell_w = origin_x + maxX + 2`,
  `cell_h = origin_y + maxY + 2` (по 1 px прозрачного поля). Размеры: 8 px → 10×12,
  12 px → 14×15, 16 px → 18×20, 18 px → 20×23, 24 px → 26×29, 32 px → 35×38,
  36 px → 39×42, 48 px → 51×56. Baseline в ячейке = `origin_y + ascent_px`
  (`ascent_px = cellAscent * size / em`, `cellAscent=1025`, `em=1000`).
- **Advance:** `MeasureString` (`GenericTypographic`, совпадает с `hmtx` TTF) с округлением
  `AwayFromZero`; для пробела U+0020 — `round(236/1000 * size)` (GenericTypographic не
  измеряет хвостовой пробел); защита от наложения: `advance = max(advance, ink_maxX + 1)`.
- **Межбуквенный интервал (`letter_spacing_px`):** 8 px → 0, 12/16/18 px → 1, 24 px → 2,
  32 px → 2, 24 small → 2, 48 px → 3, 36 small → 3; рендерер добавляет интервал между соседними
  глифами (не после последнего).
- **Сетка/атлас:** Power-of-two-атлас, сетка cols×rows подбирается по минимальной площади POT
  (кандидаты 16/20/24/28/32 колонок); символы в порядке возрастания кодовой точки.
  R8-файл `atlas_w * atlas_h` байт (coverage 0..255). PNG — 8-битный grayscale (color type 0),
  filter 0, zlib level 9, без метаданных (пишет `finalize_atlas.py`).
- **Пиксельная сетка/фильтр:** страйк рисуется 1:1 в физических пикселях экрана (без
  масштабирования текстуры), pen/baseline привязаны к целым пикселям; фильтр `NEAREST`.
  В макетах масштаб холста задаётся CSS `zoom` (не `transform: scale()`), поэтому браузер
  рисует canvas в его собственном размере (1:1 device px) без промежуточного downscale/upscale.

Детерминизм: байты GDI+ `AntiAliasGridFit` зависят от версии Windows/шрифтовой подсистемы.
Канонические байты — закоммиченные `.r8`/PNG с хешами ниже; при расхождении на другой машине
сравнивать SHA-256 и использовать закоммиченные файлы (или перегенерировать и зафиксировать
новый хеш отдельным коммитом). `metrics.json`/`metrics.js` пересобираются из `.r8`.

## 3. Состав набора и несоответствие `ui_assets.md`

Итог: **191 глиф** в каждом из 9 strikes (одинаковый набор):
- ASCII 0x20–0x7E — 95;
- кириллица: А–Я (32), а–я (32), Ё, ё — 66;
- знаки (30): `« » — – · • ° ± × ÷ − ≈ ≥ ≤ ≠ № ✓ → ← ↑ ↓ ↔ … µ ² ³ ‹ › § ©`.

**Найдено расхождение с каноном `research/06_camera_ui/ui_assets.md` §1:** в официальном TTF
IBM Plex Sans Regular (cmap содержит 951 кодовую точку) отсутствуют символы, перечисленные в
каноне как часть `ui_font`: `★ U+2605`, `☆ U+2606`, `✕ U+2715`, а также геометрия
`◄ ► ▲ ▼ ● ○ ■ □ ◆ ◇`. Присутствуют: `✓`, `→ ← ↑ ↓`, `≥ ≤ №`, `« » — – · ° ± ×`.
В макетах символы `★☆◄►` не используются: рейтинг показан как `2/3` / `3/3`, стрелки
переключателей — `← →`, крест — `×`, статусы — CSS-квадами/текстом. Если для будущих строк
нужны `★☆◄►` и геометрия, их следует добавить либо в `ui_icons` (16×16 RGBA4444), либо
отдельными процедурными глифами (решение T-074/PO, см. отчёт §10).

## 4. Артефакты и SHA-256

| Файл | Размер | Формат | SHA-256 |
|---|---:|---|---|
| `ui_font_xs.r8` | 32 768 Б | 256×128, R8 AA 0..255 | `881054c31e40911efa302fdf6191296c7246c601eb03f0ce1a4bc6bb929ed7ff` |
| `ui_font_xs.png` | 3 118 Б | PNG 8-bit grayscale | `86b8f90ee27467b3c21e928a7517fb891bf79de272e91d4def530ce5d62bd74e` |
| `ui_font_small.r8` | 65 536 Б | 256×256, R8 AA 0..255 | `c1b779dc2e713a0eea5e74c54f6bc6fad3a446b8073c7adfe1086e7d896caf79` |
| `ui_font_small.png` | 4 264 Б | PNG 8-bit grayscale | `fdadec43f9b23035acfb0bb6a9a9937a5215ceb485834d7e2700af580becff0d` |
| `ui_font.r8` | 131 072 Б | 512×256, R8 AA 0..255 | `61a106fa2a1aac3eea7d5f89ea0867896cb24ad6c2993dc1bfc183e0f7ad4b75` |
| `ui_font.png` | 6 387 Б | PNG 8-bit grayscale | `7a8b156ec4846d4fe5bb062a1e9433b3d96282f987ad089f0ab822611bb24378` |
| `ui_font_small_lg.r8` | 131 072 Б | 512×256, R8 AA 0..255 | `00e9241090a3d6503cc3812fd4b78a6d980b63a4ecf8bb2c86162b0ee665a41c` |
| `ui_font_small_lg.png` | 7 253 Б | PNG 8-bit grayscale | `569c15f3638f23e62b338a9798797b8100acd8f42041d3ebbc4484a123f506f7` |
| `ui_font_lg.r8` | 262 144 Б | 512×512, R8 AA 0..255 | `fb8ef411b474860b022c335ba404af40cf3326f1e38d220e6d347c4243ffe067` |
| `ui_font_lg.png` | 10 353 Б | PNG 8-bit grayscale | `b35966ceb00cd955a7c984a9341ff80d1cd69ceb4fb48b8f106ac6e2c3163113` |
| `ui_font_2x.r8` | 524 288 Б | 1024×512, R8 AA 0..255 | `5ca93b704553ec18afff0d74b4658ec11c3cfb193e848b2b607b9a31e5ac77df` |
| `ui_font_2x.png` | 15 298 Б | PNG 8-bit grayscale | `ee37cf87b0898ec8372002d02c1f88bccc9aa8d429cb0991751523045f4b0a70` |
| `ui_font_small_2x.r8` | 262 144 Б | 512×512, R8 AA 0..255 (байт-в-байт = `ui_font_lg.r8`) | `fb8ef411b474860b022c335ba404af40cf3326f1e38d220e6d347c4243ffe067` |
| `ui_font_small_2x.png` | 10 353 Б | PNG 8-bit grayscale (совпадает с `ui_font_lg.png`) | `b35966ceb00cd955a7c984a9341ff80d1cd69ceb4fb48b8f106ac6e2c3163113` |
| `ui_font_3x.r8` | 1 048 576 Б | 1024×1024, R8 AA 0..255 | `e10d3a6c00da6d7691d7a2c170104e41f3c0e7f966e35beaed193af371d5d666` |
| `ui_font_3x.png` | 24 369 Б | PNG 8-bit grayscale | `42c25d209c9c5daadaad4170bb20bc9a05374de3aca1207d05a7a239bd7e4db7` |
| `ui_font_small_3x.r8` | 524 288 Б | 1024×512, R8 AA 0..255 | `b63291b80d8533c53413060b0d054d19f2ea2c237ec2ee00f167cd6837821dbb` |
| `ui_font_small_3x.png` | 17 162 Б | PNG 8-bit grayscale | `01030747cd1229d874c66a703a9b7842dba29ee9a490197e4d418c855f15ebe1` |
| `metrics.json` | 235 553 Б | UTF-8 JSON (`mt-ui-font-atlas-2`, v2.1) | `4089646f8ebd879c33199c52525d6efd0dc2b7b816e4a2fc3a066b4e9a054597` |
| `metrics.js` | 235 687 Б | `window.MT_ATLAS = …` (вкл. data URI PNG) | `08b587e6b0190e1e9cbc583a89c0eb1659b4e67ed21d800c2738c92deabdc6a8` |
| `OFL-IBM-Plex.txt` | 4 456 Б | текст OFL 1.1 | `7e6b2818edbd8f6a01ae80641cc8f16a51080d08fb4e532be3a0b6f74adb07da` |

Суммарно R8: **2 981 888 Б = 2912.0 КиБ = 2.84 МиБ** (4.44 % лимита VRAM 64 МиБ); PNG:
**98 557 Б** (9 файлов). Уникальных bitmap-байт без учёта идентичного `ui_font_small_2x`
(= `ui_font_lg`, можно переиспользовать одну текстуру): **2 719 744 Б = 2.59 МиБ**
(4.05 % VRAM). Активный набор на разрешение (2 страйка): 640×360 — 32+32=64 КиБ;
1280×720 — 192 КиБ; 1920×1080 — 384 КиБ; 2560×1440 — 1024 КиБ (или 768 КиБ при общем
24 px страйке); 3840×2160 — 1.5 МиБ. Примечание: хеши `metrics.json`/`metrics.js` зависят от
включённых `png_data_uri`; при перегенерации фиксировать новые значения в этом файле.
Исходные 5 страйков v2 (8–24 px) байт-в-байт не изменились (хеши совпадают с прошлым
раундом), добавлены только 4 страйка 2×/3×.

## 5. Метрики (из `metrics.json`)

| Strike | Кегль | Ячейка | Сетка | Атлас | R8 | origin | Baseline | Ascent / descent | line_height | tracking |
|---|---:|---|---|---|---:|---|---:|---|---:|---:|
| `ui_font_xs` | 8 px | 10×12 | 20×10 | 256×128 | 32 КиБ | 1, 1 | 9.2 | 8.2 / 2.2 | 11 px | 0 px |
| `ui_font_small` | 12 px | 14×15 | 16×17 | 256×256 | 64 КиБ | 1, 0 | 12.3 | 12.3 / 3.3 | 18 px | 1 px |
| `ui_font` | 16 px | 18×20 | 16×12 | 512×256 | 128 КиБ | 1, 0 | 16.4 | 16.4 / 4.4 | 22 px | 1 px |
| `ui_font_small_lg` | 18 px | 20×23 | 20×11 | 512×256 | 128 КиБ | 1, 0 | 18.45 | 18.45 / 4.95 | 27 px | 1 px |
| `ui_font_lg` | 24 px | 26×29 | 16×17 | 512×512 | 256 КиБ | 1, -2 | 22.6 | 24.6 / 6.6 | 33 px | 2 px |
| `ui_font_2x` | 32 px | 35×38 | 16×13 | 1024×512 | 512 КиБ | 2, -2 | 30.8 | 32.8 / 8.8 | 44 px | 2 px |
| `ui_font_small_2x` | 24 px | 26×29 | 16×17 | 512×512 | 256 КиБ | 1, -2 | 22.6 | 24.6 / 6.6 | 36 px | 2 px |
| `ui_font_3x` | 48 px | 51×56 | 16×18 | 1024×1024 | 1024 КиБ | 2, -4 | 45.2 | 49.2 / 13.2 | 66 px | 3 px |
| `ui_font_small_3x` | 36 px | 39×42 | 16×12 | 1024×512 | 512 КиБ | 2, -3 | 33.9 | 36.9 / 9.9 | 54 px | 3 px |

Advance цифр 0–9: 5 / 7 / 10 / 11 / 14 / 18 / 27 px (для 8/12/16/18/24/32/48 px); пробела:
2 / 3 / 4 / 4 / 6 / 8 / 11 px. `strike_tiers`: `≤0.75` → `xs`/`xs`; `≤1.25` →
`ui_font`/`ui_font_small`; `≤1.75` → `ui_font_lg`/`ui_font_small_lg`; `≤2.5` →
`ui_font_2x`/`ui_font_small_2x`; иначе → `ui_font_3x`/`ui_font_small_3x`. В макетах
`shared/atlas-text.js` выбирает ближайший strike по `size_px` из ролей body/small
(0.5× → 8 px, 1.0× → 16/12 px, 1.5× → 24/18 px, 2.0× → 32/24 px, 3.0× → 48/36 px),
рисует 1:1 в физических пикселях (проверено `tools/check_text_pixels.py`: 0 расхождений с
bitmap атласа на 640×360/1280×720/1920×1080/2560×1440/3840×2160) и привязывает pen/baseline
к пиксельной сетке. Примечание: `ui_font_small_2x` (24 px) байт-в-байт совпадает с
`ui_font_lg` (тот же кегль/хинтинг/трекинг 2 px); в рантайме достаточно одной текстуры 24 px
на обе роли.

Примечание: старые v1-атласы (`ui_font` 16×16 ячейка, baseline 12, 1 бит/пиксель) удалены;
причина — обрезание диакритики Й/Ё на 16 px, неверный baseline (ascent 16.4 > 12), ячейка
16×16 меньше ascent+descent (20.8), наложение глифов (например, 12 px `ж` шириной 12 при
advance 9) и потеря читаемости при downscale 0.5×. Подробно — `report.md` §4–§5.
