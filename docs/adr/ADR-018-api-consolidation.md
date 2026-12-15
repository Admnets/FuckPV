# ADR-018 — Сведение mt_api v1.0 из заголовков агентов (Stage 0)

**Дата:** 2026-12-15. **Статус:** принято оркестратором.

## Контекст
Отчёты 02–07 содержат 9 заголовков `mt_api_*.h`. По §4.3 мастер-архитектуры их нужно свести в
`include/mt_api/` с каноническими именами и учесть ADR-04…07.

## Решение
1. Файлы перенесены под каноническими именами: `core_math.h`, `core_powertrain.h`, `core_body.h`,
   `fc_sitl.h`, `platform_hid.h`, `audio_synth.h`, `render_retro.h`, `camera.h`, `ui_layer.h`.
2. Дописаны отсутствовавшие в research: `mt_types.h`, `mt_constants.h`, `mt_platform.h`,
   `core_physics.h` (фасад, ADR-17), `mt_api.h`, `mt_log.h`, `mt_fs.h`.
3. ADR-04 применён: в `fc_sitl.h` поле `esc_rpm[4]` переименовано в `esc_erpm[4]`
   (электрический RPM, FC делит на `motor_pole_pairs`).
4. ADR-05/06/07 отражены в комментариях/полях `mt_types.h`, `mt_constants.h`, `core_physics.h`.
5. Публичные заголовки используют include-пути `mt_api/<header>.h` (требование `check_deps.py`).
6. Математические константы (`MT_PI_F`, `MT_GRAVITY_M_S2`, …) — в `core_math.h`;
   `mt_constants.h` содержит только не пересекающиеся с ними константы.
7. Платформенный лог — `mt_platform_log` (избегает конфликта с `mt_log` из core_math).
8. `MT_API_VERSION = 0x0100u`.

## Влияние
- `core_physics.h` содержит полный POD `cp_state` (baseline §3 + append-only поля Agent 04) и
  `cp_esc_input`; поле `erpm[4]` добавлено согласно ADR-04.
- Все 16 публичных заголовков компилируются совместно GCC 16.2.0 `-std=c17 -Wall -Wextra -Werror`.
- Изменение имён/семантики после заморозки — только новым ADR и major-версией.
