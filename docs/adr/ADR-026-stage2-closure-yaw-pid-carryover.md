# ADR-026 — Закрытие Stage 2 «FC SITL»: решение по yaw PID и carry-over ограничения

**Дата:** 2026-12-16. **Статус:** принято оркестратором по итогам `AUDIT-006`.

## Контекст
`AUDIT-006` (`docs/audit/AUDIT-006-stage2-final.md`, коммит `71199f7`) подтвердил выполнение
exit-критериев Stage 2 (`docs/ORCHESTRATOR.md` §5): `fc_step` 8 кГц (clean-room для web и
реальный цикл Betaflight 4.5.1 для desktop), детерминированные 60-с реплеи `hover_fc` и
`hover_bf`, MSP/CLI/MSP-протокол с `diff all`, Blackbox `.bbl` через W25Q128/flashfs, OSD
MAX7456, vSPI + ICM42688P/BMI270, CRSF RX, eRPM/DShot-телеметрия, IMU-шум/вибрации; вердикт
`PASS WITH FINDINGS`, BLOCKER/MAJOR нет. В находках остались MINOR A-001…A-006, которые не
блокируют гейт, но требуют фиксации решений.

## Решение
1. **Stage 2 «FC SITL» закрывается** (дата: 2026-12-16, коммит закрытия — в `docs/STATUS.md`).
   Web-путь: clean-room FC (`ADR-021`), 60 с `hover_fc`; desktop-путь: Betaflight 4.5.1 на
   Linux x86_64 (`ADR-025`), 60 с `hover_bf`. Изменения в модулях Stage 2 после закрытия —
   только через новые задачи/ADR с прогоном гейтов.
2. **Yaw PID по умолчанию в Betaflight host-HAL (A-006):** патч
   `0019-host-hal-sitl-yaw-pid.patch` выставляет `yaw P=I=20` вместо дефолтных Betaflight
   45/80. Причина: в `core_physics` момент рыскания формируется сопротивлением пропеллеров
   (медленный отклик ~0.1–0.2 с), дефолтные гейны дают bang-bang автоколебания и насыщение
   моторов. Остальные оси/дефолты Betaflight не изменены. Решение фиксируется в handoff
   `docs/handoff/fc_sitl.md`; пересмотреть при изменении модели момента рыскания/physics
   powertrain или при калибровке по стенду.
3. **Carry-over (не блокирует гейт Stage 2, вынесено в задачи):**
   - **T-016:** ручной e2e с реальным GUI Betaflight Configurator (подключение через MSP/TCP
     bridge, чтение `diff all`) и Blackbox Explorer (открытие `.bbl`) — до Stage 4/6; сохранить
     betaflight perf-harness/лог в репозитории (A-005); поправить оставшиеся устаревшие
     фрагменты документации/комментариев (A-004, вкл. комментарий `gyroCalibrationDuration`).
   - **T-017:** Windows clang-cl host-HAL (`MT_FC_BACKEND=betaflight` на Windows) — до релиза
     Windows-десктопа; сейчас desktop Betaflight — Linux x86_64, Windows — контрольная MSVC
     сборка cleanroom (A-002, D-03/D-13).
   - **T-018:** MSP DisplayPort (`FC_OSD_MODE_MSP_DP` — сейчас пустой кадр), лицензионно чистый
     шрифт MAX7456 `.mcm` (R-12, сейчас zeros-заглушка), W25Q128 capacity по `flash_kb`
     (сейчас всегда 16 МиБ), детерминизм `H Firmware date` в `.bbl` — до Stage 4/6 (A-003, D-14).
4. **Ограничения, принятые как достаточные для Stage 2:** протокольный e2e Configurator
   (не GUI), виртуальный ESC/GCR для DShot-телеметрии, упрощения модели IMU (D-15),
   `gyroCalibrationDuration=50` (D-13/D-14), `hover_bf` — rate-режим без удержания позиции
   (горизонтальный дрейф ~100 м/60 с).

## Влияние
- `include/mt_api/*`, `research/*` не меняются.
- Stage 2 закрыт; дальнейшие работы — Stage 3 (GL-ядро `render_retro`, `rr_ref`, ассетные
  секции `.mtlvl`, лайтмапы, уровни `race_ring`/`bando`) и carry-over задачи T-016…T-018.
- Повторный аудит после крупных волн/перед релизом — новый номер `AUDIT-007+`.
