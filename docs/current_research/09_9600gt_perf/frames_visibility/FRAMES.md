# Кадры visibility при 25% (T-089 addendum 2)

**Дата:** 2026-12-20
**Стенд:** NVIDIA GeForce 9600 GT, драйвер 342.01, Windows 10 LTSC 19044, вывод 1920×1080 60 Гц.
**Прототип:** temp-сборка `t089_vis_proto.exe` (не в `main`; временные правки `post_vtx.glsl`, `post_grade.glsl`, `rr_core.c`, `mt_app.c`, `mt_window_sdl.c`, `shaders/variants.json` — только в temp/worktree, в коммит не входят).
**Задача:** проверить, можно ли повысить видимость/читаемость при внутреннем масштабе 25% (480×270 → 1920×1080) с сохранением 60+ FPS на 9600 GT.

## Условия снятия

- `T089_WIN_MODE=borderless`, `T089_SCALE=25`, `T089_QUALITY=1`, `--width 1920 --height 1080 --vsync 0 --no-save --force`, вывод 1920×1080;
- `race_ring`: `--scenario stage4 --frames 100`, скриншот на `frame=100 screen=flight`;
- `bando`: `--scenario stage4-bando --frames 70`, скриншот на `frame=70 screen=flight`;
- `before`: `T089_VIS_MODE=0` — bilinear upscale (baseline combo2-специализации `post_vtx`/`post_grade`, `post_optics` как в temp-прототипе);
- `after_contrast`: `T089_VIS_MODE=9`, `T089_VIS_STRENGTH=1.5` — **рекомендуемая минимальная подготовка кадра**: в `post_vtx` на внутреннем разрешении 480×270 к одному сэмплу применяются contrast ×1,12 и saturation ×1,075 (формулы `1 + 0.08·strength`, `1 + 0.05·strength`); финальный `post_grade` остаётся однократным bilinear-сэмплом;
- `after_presharp_contrast`: `T089_VIS_MODE=8`, `T089_VIS_STRENGTH=1.5` — агрессивный вариант: 5-tap pre-sharpen на 480×270 (clamp к локальному min/max) + тот же contrast/saturation на 480×270; **не рекомендуется по умолчанию** (см. FPS ниже);
- OSD/UI рисуются после апскейла в native 1080p, в подготовку не входят и не шарпятся;
- PNG пережаты lossless (zlib 9, фильтр 0), распакованные пиксели идентичны исходным `--screenshot`; все 1920×1080 RGB8.

## Файлы

| Файл | Сцена | Режим | 1920×1080 | Размер, Б | SHA-256 |
|---|---|---|---:|---:|---|
| `race_ring_s25_before.png` | race_ring | baseline bilinear | да | 745 159 | `bf2dcfbb1d1e9a4bf32138e04efb8aa494932b0f08c40be93d8159fd3a71c1ba` |
| `race_ring_s25_after_contrast.png` | race_ring | contrast/saturation prep (mode 9) | да | 805 300 | `12a5437ce83c1851b40769b84fd8e948b038a0a3a29883e3a17520f3f15d37d5` |
| `race_ring_s25_after_presharp_contrast.png` | race_ring | pre-sharp+contrast (mode 8) | да | 831 366 | `9120d26ddaf8559efde4c2ab54e997413bd6e8d969f08aa7046deb0417d76304` |
| `bando_s25_before.png` | bando | baseline bilinear | да | 946 077 | `6053e3de7e1db2eec90013e439c1d18d838a073c067daf39442d4691eb446977` |
| `bando_s25_after_contrast.png` | bando | contrast/saturation prep (mode 9) | да | 998 392 | `d19a33b3829f56ebf80f4946c06edea818b8a7680afbb95de156d595654d7898` |
| `bando_s25_after_presharp_contrast.png` | bando | pre-sharp+contrast (mode 8) | да | 1 032 522 | `a3abe0602ebad706d9130a9da60c7b712913b72581296b4b73805e7afdd322b4` |

## FPS/ms по замерам

Замеры интервалов полётных кадров (`T089_FRAME`, `interval_ms`, `T089_PERF=1`, без `glFinish`), 1920×1080 borderless, 25%, `quality=1`.
**Важно:** в текущей сессии рабочий стол/фон давал периодические спайки 27–33 мс (см. §12.5 отчёта), поэтому медиана и mean расходятся; для baseline bando mean ниже 60 и без visibility-подготовки. Таблица — фактические числа сессии, без подгонки.

| Режим | Сцена | Прогонов | mean / median / p95, мс (среднее по прогонам) | FPS mean | Комментарий |
|---|---|---:|---|---:|---|
| baseline (`before`) | race_ring | 3 | 15,14 / 8,20 / 27,11 | 66,0 | стабильно 64,7–66,9 FPS mean |
| contrast/sat prep (mode 9) | race_ring | 3 | 16,16–16,48 / 8,74–8,78 / 29,2 (2 стабильных); третий прогон 30,56 / 26,68 — фоновый выброс | 60,7–61,9 (2 стабильных) | median +0,54 мс к baseline; 60+ в стабильных прогонах |
| pre-sharp+contrast (mode 8) | race_ring | 3 | 17,15 / 9,54 / 28,43 | 58,1–58,5 | median +1,34 мс; mean ниже 60 в загруженной сессии |
| baseline (`before`) | bando | 3 | 18,11 / 9,86 / 31,56 | 55,2 | фоновая сессия; baseline mean уже <60 |
| contrast/sat prep (mode 9) | bando | 3 | 19,63–19,69 / 11,54 / 33,8 (2 прогона); тихий прогон 13,05 / 11,50 / 16,84 | 50,8–50,9 (2); 76,6 (тихий прогон) | median +~2,3 мс к baseline; оценка на чистом T-089: 13,48+~2,3 ≈ 15,8 мс (~63 FPS) — 60+ с небольшим запасом |
| pre-sharp+contrast (mode 8) | bando | 3 | 22,56 / 17,79 / 32,89 | 44,3 | median +~8 мс к baseline; не для 60+ на 9600 GT |

Дополнительные варианты (race_ring, 25%, один прогон каждый): 5-tap CAS на 1080p — 35,69 / 38,06 мс (28,0 FPS); CAS+clarity на 1080p — 39,38 / 40,12 мс (25,4 FPS); bicubic 4×4 (16 taps) на 1080p — 58,30 / 60,55 мс (17,2 FPS); 9-tap pre-sharp на 480×270 — 22,29 / 23,34 мс (44,9 FPS); 5-tap pre-sharp на 480×270 race — 13,07 / 9,30 мс (76,5 FPS в отдельном прогоне; median +~1,0 мс к baseline), но на bando median +~5 мс (14,2–14,3 мс против 9,1–9,2 мс). Это показывает, что полноценный многотычный апскейл на 1080p и даже 9-tap pre-sharp не удерживают 60+; source-res contrast/sat — самый дешёвый вариант.

## Визуальная проверка

- Проверены кропы 1:1 (640×360, зоны с воротами/постройками/проводами) для base / contrast prep / presharp+contrast; OSD/UI на всех кадрах native и не затронуты.
- Метрика резкости (энергия luma-градиентов на кропе, без OSD): race_ring base 87,7 → contrast prep 109,7 (+25%); bando base 57,1 → contrast prep 71,5 (+25%); presharp+contrast — 104,1 / 71,8. RMS отличия от base: race_ring ~5,1; bando ~5,6 (в основном contrast/saturation, не геометрия).
- Визуально contrast prep даёт более контрастные/насыщенные объекты и чуть лучше читаемость деталей без заметных гало; pre-sharp+contrast добавляет резкость краёв, но прирост скромный относительно цены по FPS; сильные значения могут давать гало/пересыщение — strength в UI ограничивать.
- `before` и `after_*` сняты из одного temp-прототипа; лоссless-пережатие и round-trip проверены. Исходные логи и кропы остались в temp (`C:\Users\Kot\AppData\Local\Temp\gigatool\t089_vis_shots`, `t089_meas_*`, `t089_c9_*`) и в коммит не входят.
