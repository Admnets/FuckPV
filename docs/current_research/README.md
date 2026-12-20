# docs/current_research — текущие исследования Deep Researcher

Здесь Deep Researcher ведёт текущие исследования проекта (в отличие от архива `research/`,
который не редактируется). Регламент роли — `docs/DEEP_RESEARCHER.md`, шаблон отчёта —
`docs/current_research/TEMPLATE-report.md`.

## Правила

- Одно исследование = одна папка `NN_<slug>/`, главный документ — `report.md`.
- `NN` — следующий свободный номер по таблице ниже (`01`, `02`, …), `slug` — латиница
  в snake_case (`01_mtool_formats`).
- В отчёте обязательно: дата, статус (`draft` / `review` / `final`), вопросы и рамка,
  краткий вывод, альтернативы/сравнение, риски, рекомендации, источники с разделением
  на проверенные факты и оценки.
- Deep Researcher не правит код, `research/`, `docs/` вне своей папки; решения принимает
  оркестратор/product-owner.
- После сдачи отчёт строкой добавляется в таблицу ниже.

## Индекс исследований

| # | Тема | Статус | Дата | Отчёт | Основание/заказчик | Заметки |
|---|---|---|---|---|---|---|
| 01 | Общая техническая часть уровней и трасс MVP (`01_levels_common`: формат, mtool, props-каталог, мультиагентная разработка) | review | 2026-12-16 | [report.md](01_levels_common/report.md) | RESEARCH-01, L-058 (решения PO 2026-12-16) | Ветка `research/01-levels-common`; проект схемы 1.1 (`track`/`prefab`), инвентаризация `mtool`, каталог props, уточнение T-038…T-042 |
| 02 | Уровень 1 `race_ring`: геометрия, наполнение, элементы трассы, текстуры, план реализации | review | 2026-12-16 | [report.md](02_level_race_ring/report.md) | PO 2026-12-16, L-057; ADR-029; T-043; ветка `research/02-level-race-ring` | Арена 160×160 м, петля 289,5 м из 6 ворот-пропов, 16 PNG в `02_level_race_ring/textures/` (T-043), `track`-слой и `world.out_of_bounds` по ADR-029 |
| 03 | Уровень 2 `bando`: геометрия, наполнение, текстуры, элементы трассы и план реализации | review | 2026-12-16 | [03_level_bando/report.md](03_level_bando/report.md) | Оркестратор L-057/L-058/L-059, PO 2026-12-16, ADR-029, T-043; ветка `research/03-level-bando` | `layout_plan.json`, `texture_request.md`, 17 PNG в `textures/` (T-043, README.txt); учтены ADR-029/схема 1.1, `out_of_bounds`, props-only, без merge/detail_props |
| 04 | Сенсоры и оптика популярных аналоговых FPV-камер (мини-ресёрч для T-069): 7 моделей, 5 рекомендуемых профилей P1–P5 | review | 2026-12-17 | [report.md](04_fpv_lenses/report.md) | T-067, план Stage 4; ветка docs/T-067-fpv-lenses-research | Факты с источниками + оценки помечены; profiles.json; исправлена errata camera_shaders.md §1.2 (VFOV/DFOV) |
| 05 | Дизайн UI Stage 4: 5 визуальных концепций макетов основных экранов (HTML/CSS, design-time) | review (на утверждении PO) | 2026-12-17 | [report.md](05_ui_design/report.md) | T-068, план Stage 4; ветка docs/T-068-ui-design-research | Галерея: concepts/index.html; концепции: night-crt-osd, industrial-utilitarian, aviation-2000s, magazine-dark, daylight-contrast; рекомендация — концепция 1, выбор за PO |
| 06 | UI night-crt-osd: детальные макеты экранов/компонентов/настроек, PID/рейты и гараж (design), типографика и растровые атласы IBM Plex Sans v2.1 (AA/хинтинг, 9 strikes 8–48 px, 2.84 МиБ), калибровка пульта/привязки, индикаторы стиков, скроллбары, PID-таблица, ellipsis+тултипы (0 мс, следование за мышью), tip «?» (1 px, цвет текста, по высоте строки), TEXT BOX/модалки, CSS zoom 1:1 (1920/2560/4K) | final (принят PO 2026-12-18, PR #78 слит в `main`) | 2026-12-18 | [report.md](06_ui_design_night_crt/report.md) | Решение PO 2026-12-18 (T-074); ветка `research/06-ui-design-night-crt` | Завершено 2026-12-18: CALIBRATION/BINDINGS/SCROLLBARS/TIPS/COMPONENTS 3/3, стики в FLIGHT, PID-таблица, ellipsis без уменьшения кегля, тултип полной строки (ховер 0 мс, следует за мышью, фокус, safe area), tip «?» (1 px dotted, currentColor, 18/22 px, 5 мест), модалки по контенту + TEXT BOX, единая типографическая шкала плашек, атлас v2.1 (9 strikes 8–48 px, 2 981 888 Б = 2.84 МиБ, 4,44 % VRAM), 26 PNG в `previews/`, финальный полный прогон оркестратором: 210 снимков (bad=0, empty=0, audit_layout with_issues=0), `check_text_pixels` PASS (1:1), `check_tooltip` PASS, verify PASS (171/191, 0 ошибок); **T-074 не pixel-perfect — максимальная схожесть «на глаз»**; старт T-074 по отдельному указанию PO; rates-кривые/3D-модель — post-MVP |
| 08 | Паритет управления полётом cleanroom и Betaflight и остаточные дефекты полёта (T-113) | review | 2026-12-20 | [report.md](08_flight_control_parity/report.md) | T-113; промежуточный мини-ревью PO 2026-12-20 (не HR); ветка `research/08-flight-control-parity`, PR #100 | Корни: контактная модель тела (3 коллинеарные точки), RC smoothing BF до ~1 c, CRSF-центр/deadband, разные рейты/PID/FF/микшер и рабочая точка газа; гипотеза неровного спавна не подтверждена; предложены план P0/P1/P2 и e2e-матрица паритета (75+ проверок/уровни A/B) |
| 09 | NVIDIA GeForce 9600 GT: глубокий performance test-research 1920×1080 и план ускорения (T-089) | review | 2026-12-20 | [report.md](09_9600gt_perf/report.md) | T-089; промежуточный мини-ревью PO 2026-12-20 (не HR); ветка `research/09-9600gt-perf`, PR #101 | Замеры 1920×1080: cleanroom/BF ~10.3 FPS race_ring, ~10.5 FPS bando; узкие места post_optics/post_vtx/post_grade (~61–63 мс), present ~9–13 мс, меню 505–512 DC; прототип compile-time shaders + no_ca + внутренний масштаб 25–30% + borderless даёт 74–95 FPS; нативный 100% 1080p 60 FPS на 9600 GT недостижим; план P0/P1/P2 |
| 07 | Ускорение сборки FuckPV на стеке CMake+Ninja+GCC/clang-cl/MSVC/WASM и расследование зависания clang-cl 23.1.3 на `src/render/rr_core.c` (loop-vectorize в `post_update_lut` при `/O2` и отключённой FP-контракции) | review | 2026-12-20 | [report.md](07_build_speedup/report.md) | T-103 (HR-002-PP6, вне очереди по указанию PO); ветка `research/07-build-speedup` | Замеры `.ninja_log`, configure/prepare, CI-шагов; controlled-опыты: clang-cl 23 `/O2` timeout >30 с, `/O1` 0,63 с, 19.1.7 `/O2` 0,84 с, точный фикс — guarded `#pragma clang loop vectorize(disable) interleave(disable)` (0,78 с); план мер: pin LLVM, идемпотентный `prepare_betaflight`, постоянные build-каталоги, `MT_ENABLE_SDL=OFF` для headless, ccache/sccache в CI; `measurements.json` в папке |
