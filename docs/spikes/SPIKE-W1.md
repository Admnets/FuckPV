# SPIKE-W1 — Betaflight 4.5.1 SITL под Emscripten (без pthread) и clang-cl

**Дата:** 2026-12-15. **Статус:** DONE с ограничениями (Emscripten-сборка и запуск проверены
фактически; нативная Linux-сборка и clang-cl — PENDING, в окружении отсутствуют).
**Рекомендация:** desktop Betaflight 4.5.1 — продолжать (host-HAL; нужен Linux CI/WSL2 или
clang-cl); для web принять план B2-A (ADR-021, clean-room FC при той же физике).

## 1. Окружение (фактическое)

- Windows 10 x64; GCC 16.2.0 / MinGW (`C:\Temp\w64devkit\bin`); CMake 4.5.1 + Ninja 1.13.2;
  Python 3.15.2; git `C:\Program Files\Git\cmd\git.exe` (сеть/push работают); `gh` не был в PATH
  (фактически установлен: `C:\Program Files\GitHub CLI\gh.exe`, авторизован; см. `docs/DEV_SETUP.md`).
- Emscripten **7.0.5** (`emcc` — `C:\Temp\emsdk\upstream\emscripten\emcc.exe`, коммит
  `8a4769663e53a3b44b1da03809cb079b45e032a4`), Node эмсдк **24.19.0_64bit**; в системном PATH
  также Node 26.13.1 (для запуска SITL использован Node 24.19.0).
- Исходники Betaflight **4.5.1** — `C:\Temp\bf-4.5.1` (клон с тегом 4.5.1: `git describe` →
  `4.5.1`, коммит `77d01ba`, `src/main/target/SITL/` на месте). В репозиторий не добавлялись
  (submodule/копия — отдельное решение через ADR).
- `clang-cl`: `Get-Command clang-cl` → **не найден** → PENDING.
- WSL: `wsl.exe` есть, но `wsl --list --verbose` → «Нет установленных дистрибутивов» (код 1);
  нативного Linux нет → PENDING.

## 2. Что реально запускалось

### 2.1. w64devkit GCC/MinGW

`make TARGET=SITL` (воспроизведено):
```
uname reports Windows_NT
uname -m reports x86_64
mk/system-id.mk:45: *** failed to detect operating system.  Stop.
```

Прямая сборка ключевых файлов без make (1–2 попытки):
```
gcc -c src/main/drivers/serial_tcp.c -DSIMULATOR_BUILD -DSITL ...
  src/main/drivers/serial_tcp.h:23:10: fatal error: netinet/in.h: No such file or directory
gcc -c src/main/target/SITL/udplink.c -DSIMULATOR_BUILD -DSITL ...
  src/main/target/SITL/udplink.c:11:10: fatal error: sys/socket.h: No such file or directory
```
Вывод: SITL-хост-слой использует POSIX-заголовки (`netinet/in.h`, `sys/socket.h`), которых нет
в MinGW/w64devkit; «как есть» под GCC/MinGW на Windows не собирается.

### 2.2. Emscripten 7.0.5, без `-pthread`

Сборка через Makefile с переопределением ОС/компилятора (в `C:\Temp`):
```
make TARGET=SITL UNAME=Linux CROSS_CC=<emcc-wrapper> ARM_SDK_PREFIX= CCACHE= \
     OPTIMISATION_BASE= LTO_FLAGS= OPTIMISE_DEFAULT=-O2 OPTIMISE_SPEED=-O2 OPTIMISE_SIZE=-Os
```
Wrapper добавлял к `emcc`: `-Wno-error -Wno-unknown-warning-option -Wno-strict-prototypes
-Wno-deprecated-declarations`.

Блокеры флагов (upstream Makefile/SITL.mk рассчитаны на GCC):
- `Makefile:153` — `OPTIMISATION_BASE := -flto -fuse-linker-plugin -ffast-math -fmerge-all-constants`;
  `-fuse-linker-plugin` clang не поддерживает, `-ffast-math` запрещён правилом R2;
- `Makefile:256` — `-Werror ... -Wunsafe-loop-optimizations`: clang пишет
  `unknown warning option '-Wunsafe-loop-optimizations'` и падает из-за `-Werror`;
- `mk/mcu/SITL.mk:63-64` — `-Ofast` (`clang: error: argument '-Ofast' is deprecated ... [-Werror,-Wdeprecated-ofast]`);
- новые clang-предупреждения `-Wstrict-prototypes` (в upstream `-Werror`);
- `mk/mcu/SITL.mk:45-47,53,10` — изменяет `LD_FLAGS` (`-lpthread -lrt`, `-Wl,--cref`,
  `-T src/main/target/SITL/pg.ld`), несовместимые с wasm-ld.

Результат компиляции: **все 257 юнитов SITL скомпилированы** (без `-pthread`):
- `257` объектных файлов `.o`, суммарно **603 497 Б**;
- полная пересборка последовательно (без `-j`): **590 с** (~9,8 мин);
- ошибок C-исходников нет: `<pthread.h>` в sysroot Emscripten есть, юниты с pthread компилируются.

Линковка:
- через Makefile: `wasm-ld: error: unknown argument: --cref` (SITL.mk:53);
- напрямую 257 объектами, `-lm`, node-таргет, без `pg.ld`: неопределённые символы (уникальные):
  `__pg_registry_start`, `__pg_registry_end`, `__pg_resetdata_start`, `__pg_resetdata_end`,
  `IOHi`, `IOLo`. Символов `pthread_*`/сокетов в undefined нет — Emscripten линкует их стабы;
- с минимальным shim (4 символа `pg.*` + пустые `IOHi/IOLo`) и `-Wl,--gc-sections` линковка
  проходит: **`betaflight_SITL.wasm` 236 369 Б**, **`betaflight_SITL.js` 242 949 Б**.

Запуск под `node 24.19.0`:
```
[SITL] The SITL will output to IP 127.0.0.1:9002 (Gazebo) and 127.0.0.1:9001 (RealFlightBridge)
[system]Init...
Create tcpWorker error!
exit=1
```
Причина: `src/main/target/SITL/sitl.c:304` вызывает `pthread_create` (также :322, :328);
без `-pthread` стаб Emscripten возвращает ошибку `138` (проверено отдельным тестом:
`pthread_create` → `r=138`). Upstream SITL — многопоточный: UDP-сокеты (`udplink.c`, порты
9001–9004), dyad/TCP (`serial_tcp.c` + `lib/main/dyad/dyad.c`, TCP 576x), wall-clock
`clock_gettime`/`nanosleep` (`sitl.c:120,289,376-390,459`), файл `eeprom.bin` (`sitl.c:671,687`).

### 2.3. clang-cl

`clang-cl` в окружении отсутствует — проверить сборку под clang-cl невозможно. **PENDING.**

## 3. Хуки/макросы в 4.5.1 и оценка патч-сета

- Отдельных макросов `SINGLE_THREAD` / `NO_PTHREAD` / `DISABLE_THREAD` в исходниках 4.5.1 нет.
  Единственный переключатель — `SIMULATOR_MULTITHREAD` (`src/main/target/SITL/target.h:32`,
  определён безусловно). Его `#undef` отключает pthread в:
  `src/main/flight/imu.c:59-71,200-201`, `src/main/drivers/accgyro/accgyro.h`,
  `src/main/drivers/accgyro/accgyro_virtual.c`, `src/main/fc/tasks.c:625`,
  `src/main/fc/rc_modes.c:258`, но **не** в `sitl.c` и `serial_tcp.c` (там pthread безусловный).
- Файлы, требующие правок/замены (подтверждает план F из `research/02_fc_sitl`):
  1. `src/main/target/SITL/target.h` — убрать `SIMULATOR_MULTITHREAD` (и, при необходимости,
     `USE_PWM_OUTPUT`/`USE_OSD` для выбранного профиля);
  2. `src/main/target/SITL/sitl.c` — заменить pthread/UDP/dyad/wall-clock/`eeprom.bin` на host-HAL
     (виртуальные часы `tick*125 мкс`, прямой вызов входов/сенсоров и моторов, EEPROM в памяти) —
     основной объём патчей;
  3. `src/main/drivers/serial_tcp.c/.h` — исключить из сборки/заменить на виртуальный UART
     (`netinet/in.h:23`, `pthread.h:24`, `dyad.h:25`, pthread-mutex внутри);
  4. `src/main/target/SITL/udplink.c/.h` — исключить (сокеты `sys/socket.h`);
  5. `lib/main/dyad/dyad.c` — исключить (в SITL.mk:5 `MCU_COMMON_SRC`);
  6. `src/main/pg/pg.h`/`src/main/pg/pg.c` + `src/main/target/SITL/pg.ld` — wasm-ld не применяет
     `pg.ld` (`INSERT AFTER .text`, `SUBALIGN`), нужны символы
     `__pg_registry_start/end`, `__pg_resetdata_start/end` (фиксированный реестр, wasm-секции или
     эквивалент; в spike проверена только линковка с пустым shim);
  7. `IOHi`/`IOLo` — для SITL не определены (определения только в `drivers/stm32/io_stm32.c` и
     `drivers/at32/io_at32.c`; ссылки из `cli.c:1584,1586` под `USE_PWM_OUTPUT`) → заглушки в
     host-HAL или компиляция без этого кода;
  8. сборка — свой CMake-таргет `fc_sitl_bf` вместо Makefile SITL: без `-ffast-math/-Ofast/-flto/
     -fuse-linker-plugin/-lpthread/-lrt/pg.ld/--cref`, с флагами детерминизма R2, `-Wno-strict-prototypes`,
     подавлением `-Wunsafe-loop-optimizations`, `--gc-sections`.
- Оценка объёма: патч-сет **~540 строк (0001–0008)** из `research/02_fc_sitl` остаётся
  реалистичной; дополнительно выявлены пункты 6–8 (были не детализированы в отчёте).

## 4. Вывод и рекомендация

- **Desktop/Betaflight 4.5.1 — идти дальше.** Компиляция исходников 4.5.1 под clang-подобный
  компилятор подтверждена (257/257 юнитов). Нужен реальный носитель сборки: **Linux x86_64
  (CI `ubuntu-24.04` или WSL2)** для эталонной `make TARGET=SITL`, и/или **clang-cl 18+** после
  установки (MSVC — контрольная сборка без FC). Нативный MinGW/w64devkit для SITL не подходит
  (нет POSIX-заголовков).
- **Web/upstream SITL под Emscripten без pthread — не жизнеспособен «как есть»:** компилируется,
  но падает на `pthread_create` и требует замены сокетов/часов/файлов; детерминизм R1–R15 в
  upstream SITL не обеспечен (wall-clock, `simRate`, многопоточность). Технический путь на WASM
  есть только через тот же host-HAL/патч-сет и отдельную проверку детерминизма — это не
  укладывается в MVP.
- **План B2-A (web clean-room FC при той же физике) — рекомендуется принять (ADR-021):**
  фактов достаточно: web-сборка Betaflight SITL без pthread не запускается, а desktop-путь
  требует Linux/clang-cl окружения и host-HAL, которые уже запланированы в Stage 2. C10 (полная
  эмуляция FC) — только desktop.
- Для закрытия PENDING по desktop-сборке: добавить в CI/Linux окружение и/или clang-cl; проверить
  `make TARGET=SITL` на чистом Linux и host-HAL-порт `fc_sitl_bf` (Stage 2, Dev-C).

## 5. Черновик решения для ADR-021 (оркестратору; ADR-файл не создавался)

> **ADR-021 — Web: clean-room FC по плану B2-A.**
> Контекст: SPIKE-W1 (T-001) подтвердил, что Betaflight 4.5.1 SITL под Emscripten 7.0.5 без
> pthread компилируется (257/257 юнитов) и линкуется только с shim (236 КБ wasm), но не
> запускается: падение на `pthread_create` (`sitl.c:304`, код 138), зависимости от UDP/TCP
> (dyad), `clock_gettime`/`nanosleep` и файла `eeprom.bin`; детерминизм R1–R15 не обеспечен.
> Решение: для web-сборки использовать clean-room FC за `include/mt_api/fc_sitl.h` (Acro/rate
> PID + feedforward + базовые фильтры, ARM/DISARM, газ, AUX; без Configurator/CLI/MSP, Blackbox
> `.bbl`, полного OSD); физика (`core_physics`: тело, аэро, столкновения, моторы/ESC/батарея) не
> меняется. Desktop сохраняет Betaflight 4.5.1 SITL с host-HAL (C10 — только desktop).
> Последствия: web-сборка не тянет GPL-код Betaflight (лицензия продукта остаётся GPL-3.0-or-later
> из-за desktop-части; собственные модули MIT); `fc_sitl`-контракт единый; тесты контракта — на
> обоих реализациях; в `STATUS.md` фиксируется ограничение web по сравнению с desktop.

## 6. Не проверено (PENDING)

- `make TARGET=SITL` на Linux x86_64 (эталон upstream) — нет Linux/WSL-дистрибутива;
- сборка под `clang-cl` 18+ — не установлен;
- запуск пропатченного single-thread SITL с host-HAL и `check_symbols.py` для `fc_sitl` — Stage 2.
