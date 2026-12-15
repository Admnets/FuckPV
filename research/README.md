# research/ — индекс мультиагентного исследования FPV-симулятора

Итог работы 9 субагентов-исследователей (Agent 01–09). Все решения сведены и противоречия
разрешены в **[00_MASTER_ARCHITECTURE.md](00_MASTER_ARCHITECTURE.md)** — начните с него.

## Порядок чтения

1. `00_MASTER_ARCHITECTURE.md` — стек, ADR, контракты v1.0, детерминизм, план MVP, организация
   параллельной работы агентов.
2. `CONSTRAINTS.md` — жёсткие ограничения и правила, общие для всех модулей.
3. `INTERFACES_BASELINE.md` — исходные C-ABI контракты (заменены финальными заголовками из
   отчётов с учётом ADR-04, ADR-05, ADR-06).
4. Отчёты агентов по своей зоне (таблица ниже).

## Карта отчётов

| # | Агент | Папка | Главный документ | Ключевые артефакты |
|---|---|---|---|---|
| 01 | Core Architect & AI-Pipeline Lead | `01_engine_stack/` | `report.md` | `stack_matrix.md`, `repo_layout.md`, `api_contracts.md`, `agent_workflow.md` |
| 02 | Flight Controller & OSD Emulation | `02_fc_sitl/` | `report.md` | `mt_api_fc_sitl.h`, `betaflight_integration.md`, `imu_model.md`, `osd_and_msp.md`, `fc_config.schema.json` |
| 03 | Powertrain, ESC & Battery Physics | `03_powertrain_battery/` | `report.md` | `mt_api_core_powertrain.h`, `bluejay_emulation.md`, `motor_prop_model.md`, `battery_model.md`, `tests_plan.md`, `presets/` |
| 04 | Aerodynamics, Rigid Body & Determinism | `04_aerodynamics/` | `report.md` | `det_math.md`, `physics_model.md`, `collision_and_world.md`, `determinism_spec.md`, `mt_api_math.h`, `mt_api_core_body.h`, `test_vectors/`, `verify/` |
| 05 | Retro Graphics & Modular Levels | `05_graphics_levels/` | `report.md` | `mt_api_render_retro.h`, `level_schema.json`, `example_level.json`, `binary_format_mtlvl.md`, `perf_budget.md`, `shaders/`, `tools/` |
| 06 | FPV Camera, OSD Renderer & UI | `06_camera_ui/` | `report.md` (сводный) + `report_ui.md` | `mt_api_camera.h`, `mt_api_ui_layer.h`, `camera_shaders.md`, `analog_link.md`, `osd_compositing.md`, `ui_screens.md`, `garage_model.md`, `ui_assets.md`, `drone_preset.schema.json` |
| 07 | Low-Latency HID & Procedural Audio | `07_hid_audio/` | `report.md` | `mt_api_platform_hid.h`, `mt_api_audio_synth.h`, `hid_design.md`, `audio_design.md`, `presets/input_profile_elrs.json` |
| 08 | Build System, WASM & Determinism QA | `08_build_qa/` | `report.md` | `determinism_qa.md`, `tests_strategy.md`, `CMakePresets.json`, `CMakeLists-example/`, `cmake/`, `ci/`, `ci_pipeline.yml`, `scripts/` |
| 09 | AI-Content Tooling & Procedural World | `09_ai_tooling/` | `report.md` | `tool_specs.md`, `procedural_meshes.md`, `procedural_textures.md`, `lightmap_baker.md`, `ai_agent_workflow.md`, `examples/` |

Примечание: Agent 06 из-за лимитов генерации выполнен в три прогона; камера/OSD и UI описаны в
`report.md` и `report_ui.md` (дублирования нет: `report.md` — сводка обеих частей).

## Ключевые решения (кратко)

- **Стек:** C17 + C ABI, SDL3 3.4.22, glad2 (GL 2.1), собственный `render_retro`, CMake 3.28+/Ninja,
  Emscripten 7.0.5; Windows — clang-cl (Betaflight 4.5.1 SITL in-process), MSVC — контрольная сборка.
- **Лицензия:** GPL-3.0-or-later для продукта (из-за Betaflight), собственные модули — MIT.
- **Детерминизм:** `float32` без FMA/libm, `det_math` с golden-векторами, профили High 8k/8k,
  Medium 4k/4k, Low 2k/2k, реплей `.mtreplay` v2, xxHash64 каждые 100 тиков, CI-гейт на 4 платформах.
- **Уровни:** `level_schema.json` → `.mtlvl` v1, `mtool` (Python) + `mtlvl_build`/`mtbake` (C).
- **Размер:** desktop 55.8 МБ, web 45.0 МБ, универсальный пакет 69.8 МБ (<100 МБ).
- **MVP:** 70–80 агент-дней, 7 этапов (Stage 0–6), 6–8 параллельных агентов.

## Что делать дальше (Stage 0)

1. Слить заголовки агентов в `include/mt_api/` с учётом ADR-04 (`esc_erpm`), ADR-05 (удельная сила),
   ADR-06 (тик-порядок), ADR-07 (`.mtreplay` v2).
2. Развернуть репозиторий по дереву из `00_MASTER_ARCHITECTURE.md` §4.1.
3. Включить `CMakePresets.json`, `ci_pipeline.yml`, `scripts/check_deps.py` из `08_build_qa/`.
4. Запустить спайки SPIKE-W1 (Betaflight SITL под Emscripten) и SPIKE-G1 (8600 GT, GL 2.1/FBO).
