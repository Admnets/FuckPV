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
| Опционально: clang-cl 18+ / Linux CI или WSL2 | — | нужды desktop-ветки Betaflight SITL (Stage 2, PENDING) |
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
Ожидается (после T-004, дефолтный бэкенд `cleanroom`): `16/16` PASS (включая `det_hover_fc`,
`fc_sitl_unit`, `det_hover`/`det_step` после T-006). Сборка `-DMT_FC_BACKEND=stub` — `15/15`
(без `det_hover_fc`).
Опции CMake: `MT_FC_BACKEND=stub|cleanroom|betaflight` (по умолчанию `cleanroom`; `betaflight` пока
`FATAL_ERROR`), `MT_WERROR=ON`, `MT_BUILD_TESTS=ON`.

## 4. Гейты (обязательны перед PR)

```powershell
python scripts/check_deps.py
python scripts/check_flags.py --compile-commands C:\dev\build-win\compile_commands.json
python scripts/check_symbols.py --build-dir C:\dev\build-win --platform windows
```
Успех: `check_deps: OK (14 модулей, граф ацикличен)`, `check_flags: OK` (cleanroom — 15
детерминированных файлов, stub — 14), `check_symbols: OK (5 библиотек, платформа windows)`.
Для WASM: `check_flags.py ... --wasm` и `check_symbols.py --build-dir ... --platform wasm`
(нужен `llvm-nm` из Emscripten и `wasm-objdump` из wabt).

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
Ожидается `16/16` (default cleanroom, включая `det_hover_fc`; stub — `15/15`), хеши реплеев
совпадают с golden Windows. WASM-гейт `hover_fc` проверяется на Emscripten 7.0.5/CI (PENDING).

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
- Если нужны desktop-путь Betaflight SITL (Stage 2, T-005) — понадобится Linux CI/WSL2 или
  clang-cl 18+; без них desktop-путь остаётся PENDING (см. `docs/adr/ADR-021-web-cleanroom-fc.md`,
  `docs/spikes/SPIKE-W1.md`).
- CI-матрица активирована в `.github/workflows/ci.yml` (T-007): `linux-x64`, `linux-arm64`
  (QEMU), `wasm-node` (Emscripten 7.0.5 + Node 24 + wabt), `windows-msvc`; см. §10.

## 10. CI (`.github/workflows/ci.yml`)

Триггеры: `push` в `main`, `pull_request`, `workflow_dispatch`; права `contents: read`;
concurrency по `github.ref` (новый push отменяет предыдущий прогон).

| Джоб | Окружение | Что проверяет |
|---|---|---|
| `linux-x64` | ubuntu-latest, GCC, Python 3.12 | configure (Release/Ninja, default `MT_FC_BACKEND=cleanroom`) → build → `ctest` (16/16) → `check_deps`, `check_flags --compile-commands`, `check_symbols --platform linux` |
| `linux-arm64` | ubuntu-latest, `gcc-aarch64-linux-gnu` + `qemu-user` | cross через `cmake/toolchains/aarch64-linux.cmake` → build → `ctest` под QEMU (`QEMU_LD_PREFIX` и `MT_RUN_PREFIX="qemu-aarch64 -L /usr/aarch64-linux-gnu"`) → `check_deps`, `check_flags`, `check_symbols --platform linux --nm aarch64-linux-gnu-nm --objdump aarch64-linux-gnu-objdump` |
| `wasm-node` | ubuntu-latest, Emscripten 7.0.5 (`mymindstorm/setup-emsdk@v14`), Node 24, wabt (`wasm-objdump`) | toolchain `emscripten.cmake`, default cleanroom → build → `ctest` под Node (16/16, включая `det_hover_fc` и `fc_sitl_unit`) → `check_deps`, `check_flags --wasm`, `check_symbols --platform wasm --wasm build/wasm/mt_sim.wasm` |
| `windows-msvc` | windows-latest, MSVC через `ilammy/msvc-dev-cmd@v1`, LLVM tools (`llvm-nm`/`llvm-objdump`) | configure `-DCMAKE_C_COMPILER=cl` (default cleanroom), `_CRT_SECURE_NO_WARNINGS` → build → `ctest` (16/16) → `check_deps`, `check_flags`, `check_symbols --platform windows` |

Каждый джоб выгружает hash-логи детерминизма (`build/<dir>/*.hashes`, `build/<dir>/det_*/*.hashes`)
артефактом `hashes-<job>`. Локальный аналог — команды из §3–§6; для ARM64 дополнительно
`qemu-aarch64` и `binutils-aarch64-linux-gnu`.

Примечание (T-007): `scripts/check_symbols.py` исправлен — парсер `wasm-objdump -d` разбирает
фактический формат строк (`<addr>: <bytes> | <mnemonic>`), поэтому WASM-дизассемблер-скан реально
проверяет инструкции (SIMD/f64/atomics); для ARM64 `fmov` между GPR (`x/w`) и FPR (`d`) —
побитовая передача, а не double-арифметика, и не считается нарушением. `tests/unit/test_replay.c` проверяет результаты
`fread`/`fwrite` (нужно для `-Werror=unused-result` в glibc Linux), в `tests/unit/test_presets.c`
увеличен буфер под длинную строку (нужно для `-Werror=stringop-overflow` в glibc Linux).
Для ARM64 под QEMU в CI выставлен `MT_EMULATED=1`: тесты по-прежнему проверяют функциональность,
детерминизм и хеши, но пропускают проверки бюджета времени (`us/tick`) — они не имеют смысла под
эмуляцией (QEMU даёт ~1.1–1.2× накладных расходов и превышает 25/10 мкс/тик); нативный x64
(Linux/Windows/WASM) бюджеты проверяет.
