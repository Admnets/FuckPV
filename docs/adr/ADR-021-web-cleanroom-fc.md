# ADR-021 — Web: clean-room FC по плану B2-A

**Дата:** 2026-12-15. **Статус:** принято оркестратором по итогам SPIKE-W1 (T-001, PR #1).

## Контекст
SPIKE-W1 (`docs/spikes/SPIKE-W1.md`) фактически проверил Betaflight 4.5.1 SITL под
Emscripten 7.0.5 без `-pthread`:
- все 257 юнитов SITL компилируются; линковка возможна только с дополнительным shim
  (`__pg_registry_*`, `IOHi/IOLo`), размер `betaflight_SITL.wasm` 236 369 Б;
- запуск под Node 24.19.0 падает на `pthread_create` (`sitl.c:304`, код 138); upstream SITL
  зависит от UDP/TCP (dyad), `clock_gettime`/`nanosleep`, файла `eeprom.bin`, детерминизм
  R1–R15 в нём не обеспечен;
- нативный `make TARGET=SITL` не поддерживается в MinGW/w64devkit (`mk/system-id.mk:45`);
  нужна Linux-среда (CI `ubuntu-24.04`/WSL2) или `clang-cl` 18+ (в локальном окружении
  отсутствуют — PENDING для desktop-пути).

Продуктовое решение B2 уже предусматривает запасной путь: «Если SPIKE-W1 провален —
Web выходит с упрощённым FC; физика полёта та же» (clean-room FC за тем же `fc_sitl.h`,
C10 — полная эмуляция FC — только desktop).

## Решение
1. **Web-сборка использует clean-room FC** за замороженным контрактом
   `include/mt_api/fc_sitl.h` (реализация в `src/fc_sitl/`, отдельная от Betaflight):
   - Acro/rate PID + feedforward + базовые фильтры (гиро/Д-терм), ARM/DISARM, газ, AUX-каналы;
   - детерминированный `fc_step` на 8 кГц, только float32, без libm/double/аллокаций в тике,
     состояние входит в `fc_state_hash`;
   - без Betaflight Configurator/CLI/MSP, Blackbox `.bbl`, полного OSD и части режимов —
     ограничения web честно указываются в описании продукта (B5).
2. **Физика не меняется:** `core_physics` (тело, аэро, коллизии, powertrain) одинаков для
   desktop и web; меняется только FC.
3. **Desktop сохраняет Betaflight 4.5.1 SITL** с host-HAL (C10 только desktop). Для desktop
   нужен Linux-носитель сборки (CI/WSL2) или clang-cl 18+; до появления носителя desktop-путь
   Betaflight остаётся PENDING и не блокирует web-реализацию clean-room FC.
4. **Лицензия:** web-сборка не тянет GPL-код Betaflight; продукт в целом остаётся
   GPL-3.0-or-later (из-за desktop-части Betaflight), собственные модули MIT.
5. **Контракт единый:** тесты контракта `fc_sitl` прогоняются на обоих бэкендах
   (`MT_FC_BACKEND=betaflight|cleanroom|stub`); выбор бэкенда — сборкой.

## Влияние
- Stage 2: реализовать clean-room FC (задача T-003) и интеграцию реального ZOH-входа FC
  в `mt_sim`/`core_physics` (следующая задача).
- SPIKE-W1 закрыт с ограничениями (desktop Linux/clang-cl PENDING); `docs/STATUS.md`
  фиксирует ограничения web (нет MSP/CLI/Blackbox/полного OSD).
- Открытый вопрос для product-owner: индикация ограничений web в UI/описании продукта
  (сделать при интеграции UI, Stage 4).
