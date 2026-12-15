# ADR-025 — Desktop Betaflight 4.5.1: submodule, patch-set и host-HAL (T-005)

**Дата:** 2026-12-15. **Статус:** принято оркестратором (до постановки T-005).

## Контекст
По ADR-021 desktop сохраняет Betaflight 4.5.1 SITL с host-HAL (C10 — только desktop), web —
clean-room FC. SPIKE-W1 (`docs/spikes/SPIKE-W1.md`) подтвердил: исходники 4.5.1 компилируются
(257/257 юнитов), но upstream SITL многопоточный, зависит от UDP/TCP (dyad), POSIX-сокетов,
wall-clock (`clock_gettime`/`nanosleep`) и файла `eeprom.bin`; `make TARGET=SITL` не собирается
в MinGW; нужен Linux x86_64 (CI) и/или clang-cl. План работ — `research/02_fc_sitl/report.md`
(вариант F) и `betaflight_integration.md` §6–7. По правилам репозитория новая зависимость
требует ADR.

## Решение
1. **Submodule:** `third_party/betaflight` — git submodule upstream Betaflight, зафиксирован на
   теге **4.5.1** (коммит тега; SHA фиксируется в `.gitmodules`/gitlink и в `docs/handoff/fc_sitl.md`).
   Submodule **никогда не редактируется**; патч-сет применяется сборкой к копии дерева в build-каталоге.
2. **Лицензии:** Betaflight — GPL-3.0-or-later; продукт остаётся GPL-3.0-or-later (ADR-021),
   собственные модули MIT. Обновить `LICENSES/README.md` (Betaflight 4.5.1, путь submodule,
   патч-сет) и при необходимости `SOURCE_OFFER.md`. Web-сборка (cleanroom) GPL-код Betaflight не тянет.
3. **Патч-сет и host-HAL** размещаются в `src/fc_sitl/` (зона `fc_sitl`, `modules.json` уже
   содержит `private: ["third_party/betaflight"]`): патчи `src/fc_sitl/patches/0001..*.patch`,
   host-HAL/фасад — `src/fc_sitl/bf_host/` (или эквивалент, согласованный с `docs/handoff/fc_sitl.md`).
   Содержание патч-сета — по `betaflight_integration.md` §6.2: виртуальные часы
   (`tick*125 мкс`), детерминированный scheduler quantum без busy-wait, запрет sockets/pthread,
   `target.h`, RAM-EEPROM, сборка без `-ffast-math/-Ofast/-flto/-fuse-linker-plugin/-lpthread/-lrt/pg.ld`.
4. **CMake:** опция `MT_FC_BACKEND=betaflight` (desktop/Linux x86_64; default остаётся
   `cleanroom`): сборка копирует submodule в build-дерево, применяет патчи, собирает статические
   `fc_sitl_bf` и `fc_sitl` (фасад замороженного `include/mt_api/fc_sitl.h`). Флаги Betaflight:
   строгий FP (`-ffp-contract=off -fno-fast-math ...`, без FMA/SIMD), `-O2`, без LTO; допустимые
   подавления предупреждений и различия с upstream Makefile фиксируются в handoff/отчёте.
   `check_symbols.py`/`check_flags.py` применимы к betaflight-библиотеке; если upstream тянет
   запрещённые символы — устранить патчем/обвязкой или зафиксировать отклонение с обоснованием.
5. **Объём T-005 (первый срез desktop-пути — сборка и host-HAL каркас):** submodule + патч-сет
   + host-HAL (виртуальные часы/scheduler/persist minimal) + фасад-заглушка всех символов
   `fc_sitl.h` с реальным `fc_step`-циклом 8 кГц (насколько позволяет этап без виртуальной
   периферии) + сборка на Linux CI (`ubuntu-latest`) + smoke-тест (create/validate/reset/
   step 8000 тиков/destroy, детерминизм по `fc_state_hash`, 0 аллокаций в тике).
   Виртуальные SPI/IMU/OSD/Blackbox/MSP/CLI/Configurator, hover 60 с на Betaflight —
   последующие задачи (T-008+), они не входят в T-005.
6. **CI:** T-007 активирует базовую матрицу (`ci/stage0.yml` → `.github/workflows/ci.yml`);
   T-005 добавляет отдельный workflow для сборки betaflight-backend (свой файл, чтобы не
   конфликтовать с T-007) и подтверждает зелёный прогон на своём PR. `windows-msvc`-матрица
   остаётся контрольной без FC (betaflight — Linux x86_64; clang-cl — отдельная задача).

## Влияние
- `include/mt_api/*`, DAG `modules.json` не меняются (ребро `fc_sitl → third_party/betaflight`
  уже объявлено как `private`).
- Дефолтная сборка и web-путь не меняются (`MT_FC_BACKEND=cleanroom`).
- Открытые вопросы: точный объём патч-сета и допустимые libm-исключения Betaflight — по факту
  сборки; clang-cl 18+ — по появлении в CI/локально.
