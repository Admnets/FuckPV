# SPIKE-W1 — Betaflight 4.5.1 SITL под Emscripten (без pthread) и clang-cl

**Дата:** 2026-12-15. **Статус:** НЕ ЗАВЕРШЁН — локальное окружение не содержит Emscripten,
clang-cl и Linux/WSL. Выполнена подготовительная часть.

## Что проверено локально
1. Исходники Betaflight **4.5.1** получены (`git clone --depth 1 --branch 4.5.1`), в дереве есть
   `src/main/target/SITL/target.h`, `Makefile`, README SITL (`make TARGET=SITL`, только Linux x86_64).
2. Попытка `make TARGET=SITL` из w64devkit (GCC 16.2.0/MinGW на Windows):
   ```
   uname reports Windows_NT
   uname -m reports x86_64
   mk/system-id.mk:45: *** failed to detect operating system. Stop.
   ```
   Штатная сборка SITL на Windows не поддерживается — нужна Linux-среда (WSL2/Ubuntu или CI
   `ubuntu-24.04`) либо кросс-сборка Emscripten.
3. WSL-дистрибутив в окружении отсутствует; `emcc`/`clang-cl` не установлены.

## Что нужно выполнить для закрытия спайка (по плану 2 дня, Dev-C + Dev-G)
1. На Linux x86_64 (CI или WSL2): `make TARGET=SITL` на чистом Betaflight 4.5.1 — эталон
   поведения/сборки.
2. Установить emsdk (пин Emscripten 7.0.5 из ADR/плана; проверить фактическую доступность версии
   в релизах emsdk; при несовпадении — зафиксировать фактическую версию и обновить ADR).
3. Собрать SITL под `emcc -sPTHREADS=0` с патчами 0001–0008 (`FC_SITL_SINGLE_THREAD=1`):
   вырезание pthread/сокетов/dyad, виртуальные часы и планировщик.
4. Проверить `check_symbols.py`: нет `pthread_*`/`emscripten_sleep`/`futex`/shared memory.
5. Собрать под clang-cl 18+ (после vcvars64): проверить GNU statement expressions и strict-FP флаги.
6. Зафиксировать протокол: время сборки, размер `.wasm`/`.lib`, обнаруженные блокеры.

## Решение при провале (согласовано product-owner, B2-A)
Web-сборка выходит с **clean-room FC** за тем же `include/mt_api/fc_sitl.h`:
- физика (`core_physics`: тело, аэродинамика, столкновения, моторы/ESC/батарея) — без изменений;
- упрощается только FC: Acro/rate PID + feedforward + базовые фильтры, ARM/DISARM, газ, AUX;
- нет Betaflight Configurator/CLI/MSP, Blackbox `.bbl`, полного OSD и части режимов;
- C10 (полная эмуляция FC) действует только для desktop.
