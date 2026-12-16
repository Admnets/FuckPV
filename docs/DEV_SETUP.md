# DEV_SETUP.md — развёртывание разработки на новой машине

**Назначение:** минимально достаточная инструкция, чтобы начать разработку FuckPV
на другом компьютере (Windows или Linux) и пройти те же гейты, что и текущая машина.
Продуктовые и процессные правила — `AGENTS.md`, `docs/ORCHESTRATOR.md` (§15 git-процесс),
`docs/PRODUCT_DECISIONS.md`, регламент ревью с product-owner — `human-review.md`.

## 1. Что нужно установить

| Инструмент | Версия (проверенная) | Назначение |
|---|---|---|
| Git | 2.x | ветки/коммиты/PR; на Windows путь `C:\Program Files\Git\cmd\git.exe` (может отсутствовать в PATH) |
| GitHub CLI `gh` | 2.x | открытие PR, слияние; на Windows `C:\Program Files\GitHub CLI\gh.exe` (может отсутствовать в PATH) |
| Компилятор C17 | GCC 13+ (проверено GCC 16.2.0 в w64devkit на Windows; Linux gcc 13) | сборка модулей и тестов; strict-FP флаги задаёт CMake (`cmake/DeterminismFlags.cmake`) |
| CMake | ≥3.28 (проверено 4.5.1) | конфигурация |
| Ninja | 1.13.2 | генератор сборки |
| Python | ≥3.11 (проверено 3.15.2 / 3.13.3) | скрипты гейтов и генерация векторов |
| Emscripten | 7.0.5 + Node 24.19.0 (`--preset` WASM-цели) | сборка WASM и `ctest` под Node |
| wabt | 1.0.42 (`wasm-objdump.exe`) | `check_symbols.py --platform wasm` (дизассемблер) |
| clang-format | LLVM, стиль `.clang-format` (100 колонок) | форматирование; необязательно для сборки |
| Опционально: Linux x86_64/WSL2 или Windows x86_64 + clang-cl 19+ (`clang-cl`, `lld-link`, `llvm-nm`, `llvm-objdump`) | — | сборка desktop-бэкенда Betaflight (`-DMT_FC_BACKEND=betaflight`); CI `betaflight.yml` (`betaflight-desktop`, `betaflight-windows`) |
| Опционально: исходники Betaflight 4.5.1 | тег `4.5.1` | SPIKE-W1 / будущий desktop host-HAL (в репозиторий не входит) |

**Важно (Windows):** пути с кириллицей ломают `objdump`/binutils MinGW/GCC. Клонируй репозиторий
в **ASCII-путь**, например `C:\dev\FuckPV`, и собирай в ASCII-каталоге (например `C:\dev\build`).
Junction `C:\Temp\fpv → C:\dev\FuckPV` допустим как обходной путь, но проще сразу ASCII-путь.
На Linux кириллица проблемы не создаёт.

## 2. Клонирование и настройка git / gh

```powershell
& "C:\Program Files\Git\cmd\git.exe" clone https://github.com/kotik-1337/FuckPV.git C:\dev\FuckPV
cd C:\dev\FuckPV
& "C:\Program Files\Git\cmd\git.exe" config user.name "FuckPV Orchestrator"
& "C:\Program Files\Git\cmd\git.exe" config user.email "orchestrator@fuckpv.local"
```

Авторизация `gh`:
```powershell
& "C:\Program Files\GitHub CLI\gh.exe" auth login
& "C:\Program Files\GitHub CLI\gh.exe" auth status
```
Нужны scopes `repo` (PR/merge) и `read:org`; для активации `.github/workflows/` нужен scope
`workflow` (у текущего токена его нет — см. `docs/STATUS.md`, открытый пункт CI).

> `git` и `gh` в локальной среде могут отсутствовать в `PATH` — вызывай по полному пути
> или добавь их каталоги в `PATH`.

## 3. Сборка и тесты (Windows, GCC)

```powershell
$env:Path = "C:\Temp\w64devkit\bin;" + $env:Path   # каталог с gcc / cmake / ninja (у тебя свой путь)
cmake -S . -B C:\dev\build-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc
cmake --build C:\dev\build-win
ctest --test-dir C:\dev\build-win --output-on-failure
```
Ожидается (после T-010, дефолтный бэкенд `cleanroom`): `19/19` PASS (включая `det_hover_fc`,
`fc_sitl_unit`, `det_hover`/`det_step` после T-006, `check_symbols_selftest`). Сборка
`-DMT_FC_BACKEND=stub` — `18/18` (без `det_hover_fc`).
Опции CMake: `MT_FC_BACKEND=stub|cleanroom|betaflight` (по умолчанию `cleanroom`; `betaflight` —
Linux x86_64 GCC или Windows x86_64 clang-cl + lld-link, см. §3.1 и `betaflight.yml`),
`MT_WERROR=ON`, `MT_BUILD_TESTS=ON`.

### 3.1. Desktop Betaflight на Windows (clang-cl + lld-link)

Нужны VS Build Tools/Windows SDK (`vcvars64`), LLVM (`clang-cl`, `lld-link`, `llvm-nm`,
`llvm-objdump`) в PATH и Python 3.12. MSVC `link.exe` не подходит: он сливает секции
`bf_data`/`bf_bss` в `.data`/`.bss`, и PE-fallback soft-reset BF не находит регионы.

```powershell
# в окружении vcvars64.bat (ilammy/msvc-dev-cmd в CI)
$env:Path = "C:\Program Files\LLVM\bin;" + $env:Path
cmake -S . -B C:\dev\build-win-bf -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_C_COMPILER=clang-cl -DCMAKE_LINKER=lld-link `
  -DMT_FC_BACKEND=betaflight -DPython3_EXECUTABLE=C:\Python312\python.exe
cmake --build C:\dev\build-win-bf --parallel 4
ctest --test-dir C:\dev\build-win-bf --output-on-failure
python scripts/check_deps.py --root . --modules modules.json
python scripts/check_flags.py --compile-commands C:\dev\build-win-bf\compile_commands.json
python scripts/check_symbols.py --build-dir C:\dev\build-win-bf --platform windows
```

Ожидается (T-017, clang-cl 19.1.7 + lld-link 19.1.7): `ctest` **25/25** PASS (`det_hover_bf`,
smoke/vspi/osd_bb/msp/imu_noise/bench), `check_flags: OK (131, clang-cl)`, `check_symbols: OK
(7 библиотек, платформа windows)`, `check_deps: OK (14)`. Патч-сет применяется через
`scripts/betaflight_patchset.py` (GNU `patch` — основной, `git apply` — фолбэк; нормализация CRLF,
`stdin=DEVNULL` и таймаут на вызов; для патчей в `build/` `git apply` не поднимается к `.git`
родителя), COFF-секции `.data/.bss` переименовывает `scripts/coff_rename_sections.py`.

## 4. Гейты (обязательны перед PR)

```powershell
python scripts/check_deps.py
python scripts/check_flags.py --compile-commands C:\dev\build-win\compile_commands.json
python scripts/check_symbols.py --build-dir C:\dev\build-win --platform windows
```
Успех (T-010): `check_deps: OK (14 модулей, граф ацикличен)`, `check_flags: OK` (cleanroom — 20
детерминированных файлов, включая `src/render`; stub — 19; компилятор распознан как `gcc`),
`check_symbols: OK (6 библиотек, платформа windows)` (включая `render_retro`; печатается сводка
дизасма и число инструкций, при 0 инструкций — ошибка). Для WASM: `check_flags.py ... --wasm` и
`check_symbols.py --build-dir ... --platform wasm` (нужен `llvm-nm` из Emscripten и
`wasm-objdump` из wabt).

## 5. Сборка WASM (Emscripten 7.0.5 + Node 24.19.0)

```powershell
$env:Path = "C:\Temp\w64devkit\bin;C:\Temp\emsdk\upstream\emscripten;C:\Temp\emsdk\upstream\bin;C:\Temp\emsdk\node\24.19.0_64bit;C:\Temp\emsdk\python\3.13.3_64bit;" + $env:Path
$env:EMSDK = "C:\Temp\emsdk"
cmake -S . -B C:\dev\build-wasm -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/emscripten.cmake
cmake --build C:\dev\build-wasm
ctest --test-dir C:\dev\build-wasm --output-on-failure
```
Тесты `.js` запускаются через Node (`cmake/toolchains/emscripten.cmake` ищет `node` в PATH);
`scripts/run_determinism.py` сам запускает `.js` через `node` (или `MT_RUN_PREFIX`, например QEMU).
Ожидается `19/19` (default cleanroom, включая `det_hover_fc`; stub — `18/18`), хеши реплеев
совпадают с golden Windows. WASM-гейт `hover_fc` подтверждён CI job `wasm-node` (Emscripten
7.0.5/Node 24; локально Emscripten 3.1.40/wabt может отсутствовать).

## 6. Сборка и гейты Linux x86_64 (Ubuntu 20.04+)

```bash
sudo apt-get update && sudo apt-get install -y build-essential cmake ninja-build git python3
cmake -S . -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc
cmake --build build/linux
ctest --test-dir build/linux --output-on-failure
python3 scripts/check_deps.py
python3 scripts/check_flags.py --compile-commands build/linux/compile_commands.json
python3 scripts/check_symbols.py --build-dir build/linux --platform linux
```
Кросс-ARM64 (опционально): `cmake/toolchains/aarch64-linux.cmake`, запуск тестов через
`qemu-aarch64` и `MT_RUN_PREFIX` (см. `ci/stage0.yml`).

## 7. Полезные команды симулятора

```powershell
# реплей сценария и hash-лог
C:\dev\build-win\mt_sim.exe --headless --replay tests/replays/hover.mtreplay --scenario hover --out hover.hashes --platform windows
# генерация реплея сценария
C:\dev\build-win\mt_sim.exe --headless --gen-replay tests/replays/hover.mtreplay --scenario hover --ticks 80000 --hash-every 100
# выбор пресета дрона (JSON)
C:\dev\build-win\mt_sim.exe --headless --replay tests/replays/free_fall.mtreplay --preset-name 5
# FC-сценарий hover_fc 60 с (только сборка MT_FC_BACKEND=cleanroom, по умолчанию)
C:\dev\build-win\mt_sim.exe --headless --replay tests/replays/hover_fc.mtreplay --scenario hover_fc --out hover_fc.hashes --platform local
```
Сценарии: `free_fall | hover | step | terminal | crash | hover_fc` (последний — только в
cleanroom-сборке); пресеты — `presets/drone_*.json` (`--preset <file>` или `--preset-name <3|5|7>`).
Golden: `tests/determinism/golden/*.hashes`.

## 8. Правила репозитория (кратко)

- `research/` — архив, **не редактируется**; `include/mt_api/` — замороженный контракт,
  изменения только через ADR и инкремент `MT_API_VERSION` (только оркестратор).
- Ветки/коммиты/PR/ревью — `docs/ORCHESTRATOR.md` §15: ветка `<type>/<T-NNN>-<slug>`,
  коммит Conventional Commits + `Refs: T-NNN`, PR `[T-NNN] <итог>`; субагент не сливает PR и
  не пушит в `main`.
- Оркестратор обязан вызывать субагентов для разработки и не пишет код сам (если пользователь
  явно не потребовал срочно решить задачу).
- Не коммитить бинарники, `build/`, секреты и временные файлы (`.gitignore` уже покрывает `build/`).
- Human-Review Session: запуск с чистым контекстом — «прочитай `human-review.md` и следуй роли».

## 9. Что ещё нужно знать на второй машине

- Локальные каталоги текущей машины (`C:\Temp\emsdk`, `C:\Temp\w64devkit`, `C:\Temp\wabt`,
  `C:\Temp\bf-4.5.1`) не входят в репозиторий — их нужно установить/склонировать по версиям
  из §1; пути в скриптах и CMake на них не завязаны.
- Секреты/токены в репозиторий не пишутся: авторизация `gh`/git — через `gh auth login` и
  credential storage машины.
- Desktop-путь Betaflight SITL (`-DMT_FC_BACKEND=betaflight`, T-005/T-008/T-017) собирается на
  Linux x86_64 (Ubuntu/WSL2) и Windows x86_64 (clang-cl + lld-link) и проверяется CI
  `betaflight.yml` (`betaflight-desktop`, `betaflight-windows`). MSVC cl для betaflight не
  поддерживается; cleanroom Windows MSVC не менялся. См. `docs/handoff/fc_sitl.md`.
- CI-матрица активирована в `.github/workflows/ci.yml` (T-007): `linux-x64`, `linux-arm64`
  (QEMU), `wasm-node` (Emscripten 7.0.5 + Node 24 + wabt), `windows-msvc`; desktop-путь —
  `.github/workflows/betaflight.yml` (`push` в `main` + `pull_request`, SHA submodule
  проверяется жёстко); см. §10.

## 10. CI (`.github/workflows/ci.yml`)

Триггеры: `push` в `main`, `pull_request`, `workflow_dispatch`; права `contents: read`;
concurrency по `github.ref` (новый push отменяет предыдущий прогон).

| Джоб | Окружение | Что проверяет |
|---|---|---|
| `linux-x64` | ubuntu-latest, GCC, Python 3.12 | configure (Release/Ninja, default `MT_FC_BACKEND=cleanroom`) → build → `ctest` (19/19) → `check_deps`, `check_flags --compile-commands`, `check_symbols --platform linux` |
| `linux-arm64` | ubuntu-latest, `gcc-aarch64-linux-gnu` + `qemu-user` | cross через `cmake/toolchains/aarch64-linux.cmake` → build → `ctest` под QEMU (`QEMU_LD_PREFIX` и `MT_RUN_PREFIX="qemu-aarch64 -L /usr/aarch64-linux-gnu"`) → `check_deps`, `check_flags`, `check_symbols --platform linux --nm aarch64-linux-gnu-nm --objdump aarch64-linux-gnu-objdump` |
| `wasm-node` | ubuntu-latest, Emscripten 7.0.5 (`mymindstorm/setup-emsdk` v14, pin SHA), Node 24, wabt (`wasm-objdump`) | toolchain `emscripten.cmake`, default cleanroom → build → `ctest` под Node (19/19, включая `det_hover_fc`, `fc_sitl_unit`, `check_symbols_selftest`) → `check_deps`, `check_flags --wasm`, `check_symbols --platform wasm --wasm build/wasm/mt_sim.wasm` |
| `windows-msvc` | windows-latest, MSVC через `ilammy/msvc-dev-cmd` (pin SHA), LLVM tools (`llvm-nm`/`llvm-objdump`) | configure `-DCMAKE_C_COMPILER=cl` (default cleanroom), `_CRT_SECURE_NO_WARNINGS` → build → `ctest` (19/19) → `check_deps`, `check_flags`, `check_symbols --platform windows` |

Каждый джоб выгружает hash-логи детерминизма (`build/<dir>/*.hashes`, `build/<dir>/det_*/*.hashes`)
артефактом `hashes-<job>`. Локальный аналог — команды из §3–§6; для ARM64 дополнительно
`qemu-aarch64` и `binutils-aarch64-linux-gnu`.

Примечание (T-007/T-010): `scripts/check_symbols.py` исправлен — парсер `wasm-objdump -d`
разбирает фактический формат строк (`<addr>: <bytes> | <mnemonic>`), с T-010 (A-001) считает
распознанные инструкции по модулям/платформе и падает при 0 инструкций/пропавших объектах;
самотест `tests/tooling/test_check_symbols.py` (ctest `check_symbols_selftest`) проверяет парсер
WASM/x86/ARM и libm-список (A-002); для ARM64 `fmov` между GPR (`x/w`) и FPR (`d`) — побитовая
передача, а не double-арифметика, и не считается нарушением. `tests/unit/test_replay.c` проверяет результаты
`fread`/`fwrite` (нужно для `-Werror=unused-result` в glibc Linux), в `tests/unit/test_presets.c`
увеличен буфер под длинную строку (нужно для `-Werror=stringop-overflow` в glibc Linux).
Для ARM64 под QEMU в CI выставлен `MT_EMULATED=1`: тесты по-прежнему проверяют функциональность,
детерминизм и хеши, но пропускают проверки бюджета времени (`us/tick`) — они не имеют смысла под
эмуляцией (QEMU даёт ~1.1–1.2× накладных расходов и превышает 25/10 мкс/тик); нативный x64
(Linux/Windows/WASM) бюджеты проверяет.
T-010: оба workflow (`ci.yml`, `betaflight.yml`) пиннят actions на commit SHA; `betaflight.yml`
также запускается на `push` в `main` и проверяет SHA submodule `77d01ba…`.
Desktop-путь (`.github/workflows/betaflight.yml`): `betaflight-desktop` (ubuntu-latest, GCC,
`MT_FC_BACKEND=betaflight`, ctest 25/25, check_deps/flags/symbols) и `betaflight-windows`
(windows-latest, clang-cl + lld-link из LLVM/choco fallback, `ilammy/msvc-dev-cmd`, ctest 25/25,
check_deps/flags/symbols `--platform windows`); SHA submodule `77d01ba…` проверяется в обоих
job'ах.
