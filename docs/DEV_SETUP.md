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
| clang-format | LLVM (из комплекта 20.1.8), стиль `.clang-format` (100 колонок) | форматирование; необязательно для сборки |
| Опционально: Linux x86_64/WSL2 или Windows x86_64 + **LLVM/clang-cl 20.1.8** (`clang-cl`, `lld-link`, `llvm-nm`, `llvm-objdump`) | **20.1.8** — единая закреплённая версия (решение PO 2026-12-20); **19.1.7 — только локальный fallback** | Windows cleanroom-сборка (preset `windows-clangcl-cleanroom`, T-108) и сборка desktop-бэкенда Betaflight (`-DMT_FC_BACKEND=betaflight`); CI `ci.yml` (`windows-clangcl-cleanroom`, `windows-msvc`) и `betaflight.yml` (`betaflight-desktop`, `betaflight-windows`) |
| Опционально: исходники Betaflight 4.5.1 | тег `4.5.1` | SPIKE-W1 / будущий desktop host-HAL (в репозиторий не входит) |

**Версия LLVM/clang-cl (Windows, T-104):** целевая и CI-версия — **20.1.8** (`clang-cl`,
`lld-link`, `llvm-nm`, `llvm-objdump` из одного релиза `llvmorg-20.1.8`; официальный источник —
<https://github.com/llvm/llvm-project/releases/tag/llvmorg-20.1.8>, ассет
`LLVM-20.1.8-win64.exe`). CI (`betaflight-windows` в `.github/workflows/betaflight.yml`,
`windows-msvc` и `windows-clangcl-cleanroom` в `.github/workflows/ci.yml`) проверяет версии инструментов (`clang-cl --version`,
`lld-link --version`, `llvm-nm --version`, `llvm-objdump --version`): предустановленный LLVM
используется только при точном совпадении версии 20.1.8, при несовпадении workflow скачивает и
ставит официальный релиз 20.1.8 в `C:\LLVM-20.1.8`; любая ошибка установки/проверки версии
валит job (без `choco install llvm` без версии и без непроверенного `C:\Program Files\LLVM`).
Версия **19.1.7** допустима только как локальный fallback (например, если 20.1.8 недоступна);
в CI она не используется. Версия компилятора (20.1.8) должна входить в ключ любого кэша
компиляции (`ccache`/`sccache`/`actions/cache`).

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
$env:Path = "C:\Temp\w64devkit\bin;" + $env:Path   # каталог с gcc / cmake / ninja (у тебя путь свой)
cmake -S . -B C:\dev\build-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc
cmake --build C:\dev\build-win
# T-046: default (fast) набор — без метки `slow`, параллельно (независимые тесты)
ctest --test-dir C:\dev\build-win --output-on-failure -LE slow -j 4
# T-046: полный double-run детерминизма level-тестов — отдельно (метка `slow`)
ctest --test-dir C:\dev\build-win -L slow -j 2
```
Ожидается (после T-046/T-049, дефолтный бэкенд `cleanroom`): default-набор **34/34** PASS
(включая `level_race_ring_test` и `level_bando_fast` в fast-режиме — один прогон пайплайна;
`det_hover_fc`, `fc_sitl_unit`, `check_symbols_selftest` и др.); метка `slow` —
`level_race_ring_test_slow` и `level_bando_test` (полный двойной прогон + детерминизм, кэш
не используется). Сборка `-DMT_FC_BACKEND=stub` — `32/32` fast (без `det_hover_fc`).
Бюджеты времени (нативная машина, 4 CPU): default `ctest -LE slow -j 4` ≤ 90 с
(замер T-049: **49,6–52,5 с** на тёплом кэше gen-texture, **~73 с** холодный прогон;
до T-049 — 96–120 с; см. `docs/handoff/ci_testing.md` §8); полный `ctest -L slow -j 2` —
отдельный ограниченный запуск (замер T-049: 2/2 PASS за 59,8 с; race_ring full 56,5 с,
bando full 59,8 с). Тяжёлые level-тесты несут метку `level`
(плюс `slow` для double-run) и исключаются в QEMU ARM64 (`-LE "slow|level"`) и betaflight-job'ах;
в PR-джобах `linux-x64`/`windows-msvc` выполняется только быстрый default-набор.
Опции CMake: `MT_FC_BACKEND=stub|cleanroom|betaflight` (по умолчанию `cleanroom`; `betaflight` —
Linux x86_64 GCC или Windows x86_64 clang-cl + lld-link, см. §3.1 и `betaflight.yml`),
`MT_WERROR=ON`, `MT_BUILD_TESTS=ON`.

### 3.1. Desktop Betaflight на Windows (clang-cl + lld-link)

Нужны VS Build Tools/Windows SDK (`vcvars64`), **LLVM/clang-cl 20.1.8** (`clang-cl`, `lld-link`,
`llvm-nm`, `llvm-objdump`; 19.1.7 — только локальный fallback) в PATH и Python 3.12. MSVC
`link.exe` не подходит: он сливает секции `bf_data`/`bf_bss` в `.data`/`.bss`, и PE-fallback
soft-reset BF не находит регионы.

```powershell
# в окружении vcvars64.bat (ilammy/msvc-dev-cmd в CI)
# Проверить, что используется закреплённая версия (ожидается 20.1.8):
clang-cl --version | Select-Object -First 1
lld-link --version | Select-Object -First 1
# LLVM 20.1.8: C:\Program Files\LLVM\bin или C:\LLVM-20.1.8\bin (куда CI ставит
# официальный релиз, если предустановленная версия не совпала)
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

Ожидается (T-017 — исторический замер на clang-cl 19.1.7 + lld-link 19.1.7; с T-104 закреплена
единая версия **clang-cl 20.1.8 + lld-link 20.1.8**, подтверждается CI `betaflight-windows`):
`ctest -LE "slow|level"` — unit/smoke/bench
(`det_hover_bf`, smoke/vspi/osd_bb/msp/imu_noise/bench; level-тесты в betaflight-сборке
исключаются по метке `level`, они покрыты в `ci.yml`), `check_flags: OK (131, clang-cl)`,
`check_symbols: OK (7 библиотек, платформа windows)`, `check_deps: OK (14)`. Патч-сет применяется через
`scripts/betaflight_patchset.py` (GNU `patch` — основной, `git apply` — фолбэк; нормализация CRLF,
`stdin=DEVNULL` и таймаут на вызов; для патчей в `build/` `git apply` не поднимается к `.git`
родителя), COFF-секции `.data/.bss` переименовывает `scripts/coff_rename_sections.py`.

**Флаги оптимизации — только через CMake (T-104 / P0-3):** ручные правки сгенерированного
`build.ninja` (в частности подмена `/O2` на `/O1` для `src/render/rr_core.c` или других файлов)
**не допускаются**. `scripts/check_flags.py` проверяет `compile_commands.json`, где при ручной
правке `build.ninja` остаётся `/O2`, поэтому такая правка маскирует расхождение и нарушает
политику «эффективный `/O2`». Флаги детерминизма и `/O2` задаёт `cmake/DeterminismFlags.cmake`;
повторный configure (`cmake -S . -B C:\dev\build-win-bf ...`) перегенерирует `build.ninja` и
сохраняет `/O2` (как и `compile_commands.json`). Если в `build.ninja` обнаружен `/O1` — повторно
сконфигурируйте каталог и пересоберите, а не правьте сгенерированный файл. Проблема зависания
clang-cl 23.1.3 на `rr_core.c` решается закреплением 20.1.8 (T-104) и guarded pragma в коде
(T-105), а не сменой флагов оптимизации.

### 3.2. Переиспользуемые build-каталоги и быстрые итерации (T-107)

Замеры и обоснование — `docs/current_research/07_build_speedup/report.md` (T-103).

1. **Постоянный build-каталог на ветку/задачу.** Не удаляй и не пересоздавай каталог на каждую
   задачу: держи один каталог (например, `build/windows-headless-nosdl` в своём worktree) и
   переиспользуй его. Повторный configure — ~1 с (вместо ~58 с свежего с SDL), SDL3/Betaflight
   при этом не пересобираются.
2. **Никогда не делись одним изменяемым build-каталогом между параллельными агентами** (риск
   загрязнения объектов и тестов, ложные hash mismatch в `det_*` — L-133). Для параллельных задач —
   отдельные worktree и отдельные build-каталоги; для последовательных задач каталог
   переиспользуется.
3. **Быстрая итерация на Windows — headless-пресет без SDL.** В окружении `vcvars64.bat`:
   ```powershell
   cmake --preset windows-headless-nosdl    # MT_ENABLE_SDL=OFF, MT_HEADLESS=ON, MT_ENABLE_VIEWER=OFF, MT_FC_BACKEND=cleanroom
   cmake --build --preset windows-headless-nosdl --target mt_sim
   cmake --build --preset windows-headless-nosdl --target mt_app
   ```
   Configure ~1 с вместо ~58,5 с (SDL3 не подключается, 267 объектов SDL3 отсутствуют; `platform_hid`
   собирается с виртуальным бэкендом), CPU сборки ~58 с вместо ~227,5 с по T-103. Для итераций
   собирай конкретную цель (`--target mt_app`/`--target mt_sim`), а при необходимости отключай
   тесты/инструменты через `-DMT_BUILD_TESTS=OFF`. В этом пресете нет desktop-окна/GL/HID — для их
   проверки нужна сборка с SDL.
4. **Релизные и desktop-сборки/артефакты — только с `MT_ENABLE_SDL=ON`.** Пресет
   `windows-headless-nosdl` предназначен только для локальной headless-разработки; существующие
   релизные/desktop-пресеты (`windows-clangcl`, `windows-msvc`, `linux-gcc`, `linux-arm64`, `wasm-*`)
   остаются с `MT_ENABLE_SDL=ON` и не меняются.
5. **Компилятор и Betaflight.** После T-104 целевой компилятор — **clang-cl 20.1.8** (19.1.7 — только
   локальный fallback). После T-106 `prepare_betaflight` идемпотентен (stamp по SHA submodule,
   патчей и скриптов): повторный configure betaflight-каталога не удаляет/не перепатчивает `bf-src`
   и не пересобирает 106–109 BF-объектов; `-DBF_PREPARE_FORCE=ON` — только для принудительной
   переподготовки.
6. **Не запускай тяжёлые сборки параллельно без необходимости.** Полные сборки с SDL3/Betaflight и
   `ctest` конкурируют за CPU; для параллельных задач используй изолированные build-каталоги и
   минимальные цели, а полную сборку SDL/Betaflight и полный `ctest` оставляй CI или
   последовательному прогону.
7. **Обрезка SDL3 (T-110).** При сборке SDL3 из `third_party/SDL` отключены неиспользуемые проектом
   подсистемы: `SDL_AUDIO`, `SDL_GPU`, `SDL_RENDER`, `SDL_CAMERA`, `SDL_HAPTIC`, `SDL_DIALOG`,
   `SDL_POWER`, `SDL_SENSOR`, `SDL_TRAY` = `OFF`; сохранены `SDL_VIDEO`, `SDL_JOYSTICK`, `SDL_HIDAPI`
   (встроенный HIDAPI), события/таймер/потоки (базовое ядро SDL3). Проверено (GCC 16.2.0 и
   clang-cl 23.1.3, полный `ctest -LE slow -j 4` — 59/59, включая `platform_hid_smoke` с реальным
   перечислением HID-устройств, `mt_app_gl_smoke`, `mt_app_e2e`, `render_golden_test`, `det_*`):
   SDL-сборка дешевле на ~15–41 с CPU (GCC) и ~15–27 с CPU (clang-cl), configure — на ~4 с (GCC),
   `mt_app.exe` меньше на ~0.9–1.2 МБ. Если в post-MVP понадобится `platform_audio`/`audio_synth`,
   `SDL_AUDIO` нужно вернуть в `ON` (аналогично для остальных подсистем).

### 3.3. Windows cleanroom на clang-cl 20.1.8 (T-108, рекомендуется)

После валидации T-108 локальная Windows cleanroom-сборка (`MT_FC_BACKEND=cleanroom`, без
Betaflight) рекомендуется на **clang-cl 20.1.8 + lld-link** — preset
`windows-clangcl-cleanroom` (SDL3/desktop как у `windows-clangcl`, `/D_CRT_SECURE_NO_WARNINGS`).
По T-103 clang-cl расходует ~2× меньше CPU, чем MinGW GCC на полной сборке с SDL3
(98,8 с против 227,5 с CPU); `linux-gcc`/`linux-arm64` (GCC) и MSVC-покрытие (`windows-msvc`)
сохраняются в CI. Запускать в окружении `vcvars64.bat` с LLVM 20.1.8 в PATH (`clang-cl`,
`lld-link`; 19.1.7 — только локальный fallback).

```powershell
clang-cl --version | Select-Object -First 1   # ожидается clang version 20.1.8
lld-link --version | Select-Object -First 1   # ожидается LLD 20.1.8
cmake --preset windows-clangcl-cleanroom
cmake --build --preset windows-clangcl-cleanroom
ctest --test-dir build/windows-clangcl-cleanroom --output-on-failure -LE slow -j 4
python scripts/check_deps.py --root . --modules modules.json
python scripts/check_flags.py --compile-commands build/windows-clangcl-cleanroom/compile_commands.json
python scripts/check_symbols.py --build-dir build/windows-clangcl-cleanroom --platform windows
```

Валидируется CI job `windows-clangcl-cleanroom` (`.github/workflows/ci.yml`, T-108) на
закреплённом clang-cl 20.1.8: configure cleanroom через preset → build → `ctest -LE slow -j 4`
— 54/54 без падений (48 passed, 6 GL-зависимых тестов skipped, как в `windows-msvc`: в CI нет
GL-контекста; среди пройденных — CPU-golden `mt_ref_render_test`, `level_race_ring_test`,
`level_bando_fast` и все `det_*`, включая `det_hover_fc`; GL golden/SSIM `render_golden_test`
проверяется в Linux job `llvmpipe-smoke`) → `check_deps: OK (14)`,
`check_flags: OK (30, clang-cl)`, `check_symbols: OK (9 библиотек, платформа windows)`.
Замер CI (два прогона PR): build CPU sum 75,46–89,84 с / 150 задач (шаг Build ~14–17 с,
весь job 2m09s–2m18s).
Для быстрой headless-итерации без SDL/окна используй `windows-headless-nosdl` (§3.2), для
релизной desktop-сборки с Betaflight — `windows-clangcl` (§3.1), для контрольной MSVC-сборки —
`windows-msvc`/CI job `windows-msvc`.

### 3.4. Внешний кэш компиляции (T-109, опционально)

Инструмент выбран по замерам: **sccache v0.22.0** (GCC и clang-cl 20.1.8).
`ccache 4.14.4` для GCC работает (107/113 попаданий на тёплом кэше), но для **clang-cl
исключает все TU** с флагами strict-FP `/clang:-...` как `unsupported_compiler_option`
(113/113 uncacheable), поэтому для Windows clang-cl не подходит. Внешний инструмент
**не обязателен**: по умолчанию `MT_COMPILER_CACHE=OFF`, без него сборка идёт как раньше;
`compile_commands.json` от launcher-а не меняется (флаги/гейты проверяются по-прежнему).

- CMake: `-DMT_COMPILER_CACHE=ON` (поиск `sccache`, затем `ccache` в PATH),
  `-DMT_COMPILER_CACHE_TOOL=auto|sccache|ccache`, `-DMT_COMPILER_CACHE_PROGRAM=<путь>`.
  Если инструмент не найден — предупреждение и сборка без кэша. Пресет:
  `windows-clangcl-cleanroom-cache` (наследует `windows-clangcl-cleanroom`, `MT_COMPILER_CACHE=ON`).
- Локально (PowerShell, sccache в PATH или через `MT_COMPILER_CACHE_PROGRAM`):
  ```powershell
  $env:SCCACHE_DIR = "C:\dev\sccache"                    # каталог кэша (вне репозитория)
  $env:SCCACHE_BASEDIRS = (Resolve-Path .).Path          # попадания между worktree/каталогами
  cmake --preset windows-clangcl-cleanroom-cache
  cmake --build --preset windows-clangcl-cleanroom-cache
  sccache --show-stats
  ```
  Для GCC/headless: `cmake -S . -B build/... -DMT_ENABLE_SDL=OFF -DMT_COMPILER_CACHE=ON ...`.
  `SCCACHE_BASEDIRS` задавай одинаково на холодном и тёплом прогонах (иначе ключи
  не совпадут); `SCCACHE_DIR` вне репозитория и не коммитится.
- Замеры T-109 (Ryzen 5 3600, `-j6`; GCC cleanroom `MT_ENABLE_SDL=OFF`, 113 компиляций;
  clang-cl 20.1.8 cleanroom `MT_ENABLE_SDL=OFF`, 113 компиляций):
  - GCC без кэша: configure 1,2 с, build 13,9–15,1 с; sccache холодный 15,4/16,7 с (1–15
    попаданий на дубли внутри сборки), тёплый 6,4–7,2 с, **107/113 попаданий (94,7 %)**,
    6 промахов, 0 ошибок кэша;
  - clang-cl 20.1.8 без кэша: configure+build 16,2 с; ccache холодный/тёплый 12,2/12,1 с,
    **0 попаданий, 113/113 uncacheable**; sccache холодный 11,1 с, тёплый 5,6 с,
    **107/113 попаданий (94,7 %)**, 6 промахов, 0 ошибок;
  - смена флага (`-D...`) или компилятора (GCC → clang-cl в том же `SCCACHE_DIR`) даёт
    промах, повтор с тем же ключом — попадание; `ctest -LE slow -j4` на кэшированной
    сборке GCC: 58/58 (1 SKIP `mt_app_gl_smoke` без GL), `check_deps`/`check_flags`/
    `check_mojibake` — OK.
- CI: sccache включается в `linux-x64`, `windows-clangcl-cleanroom` (`ci.yml`) и
  `betaflight-desktop`, `betaflight-windows` (`betaflight.yml`) через
  `mozilla-actions/sccache-action` (SHA-pin, версия `v0.22.0`) и GHA cache backend
  (`SCCACHE_GHA_ENABLED=true`). `SCCACHE_GHA_VERSION` включает ОС/архитектуру/компилятор
  (clang-cl 20.1.8)/флаги strict-FP; в `SCCACHE_BASEDIRS` передаётся `github.workspace`.
  На `pull_request` из того же репозитория — `SCCACHE_GHA_RW_MODE=READ_ONLY` (только
  чтение базового кэша, без записи из PR); запись — на
  `push main`/`schedule`/`workflow_dispatch`. На PR из форков GHA-бэкенд отключён
  (`SCCACHE_GHA_ENABLED=false`: у форков нет токенов/записи в кэш) — sccache работает с
  локальным диском. Секреты не нужны (`github.token`/встроенные `ACTIONS_*` от action).
  Откат: убрать шаг action/env и `-DMT_COMPILER_CACHE=ON` (или локально
  `-DMT_COMPILER_CACHE=OFF`); для сброса GHA-кэша — увеличить суффикс `SCCACHE_GHA_VERSION`.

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

### 6.1. EGL/GLX + Mesa llvmpipe smoke (T-047, Linux)

```bash
sudo apt-get update && sudo apt-get install -y ninja-build cmake gcc binutils \
  mesa-utils libegl1 libegl-mesa0 libgl1 libgl1-mesa-dri libglx-mesa0 libx11-6 xvfb
cmake -S . -B build/llvmpipe -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc
cmake --build build/llvmpipe --target mt_gl_smoke mt_ref_render
# probe/bench — EGL surfaceless без X-сервера (после фикса T-047 в mt_platform.c):
LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe build/llvmpipe/mt_gl_smoke \
  --level tests/fixtures/rr_ref/synthetic_assets.mtlvl --width 640 --height 360 \
  --camera preview --out /tmp/smoke.png
# тесты GL/golden под Xvfb; strict-режим запрещает SKIP 77 и требует llvmpipe:
LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe MT_GL_REQUIRE_RENDERER=llvmpipe \
  xvfb-run -a ctest --test-dir build/llvmpipe \
  -R '^(mt_gl_smoke_test|render_golden_test)$' -V --no-tests=error
```
Ожидается `GL_RENDERER=llvmpipe (LLVM …)`, `mt_gl_smoke_test` 98/0, `render_golden_test`
569/0 (SSIM ≥ 0,98 / outlier ≤ 0,5 % без ослабления). В CI это job `llvmpipe-smoke`
(`.github/workflows/ci.yml`); результаты T-047 — `docs/perf/render_retro.md` §18.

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
  Linux x86_64 (Ubuntu/WSL2) и Windows x86_64 (clang-cl + lld-link **20.1.8**, T-104; 19.1.7 —
  только локальный fallback) и проверяется CI `betaflight.yml` (`betaflight-desktop`,
  `betaflight-windows`). MSVC cl для betaflight не поддерживается; cleanroom Windows MSVC не
  менялся. См. `docs/handoff/fc_sitl.md`.
- CI-матрица активирована в `.github/workflows/ci.yml` (T-007): `linux-x64`, `linux-arm64`
  (QEMU), `wasm-node` (Emscripten 7.0.5 + Node 24 + wabt), `windows-msvc`,
  `windows-clangcl-cleanroom` (T-108, clang-cl 20.1.8), `linux-x64-sdl` (T-112, только
  schedule/workflow_dispatch); desktop-путь — `.github/workflows/betaflight.yml` (`push` в
  `main` + `pull_request`, SHA submodule проверяется жёстко); см. §10.

## 10. CI (`.github/workflows/ci.yml`)

Триггеры: `push` в `main`, `pull_request`, `workflow_dispatch`, ночной `schedule` (T-046, для
полного `slow`-job'а); права `contents: read`; concurrency по `github.ref` (новый push отменяет
предыдущий прогон). Job `linux-x64-sdl` (T-112) исполняется только на `schedule` и
`workflow_dispatch` (на PR/push пропускается `if:`, в обязательные PR-проверки не входит).

| Джоб | Окружение | Что проверяет |
|---|---|---|
| `linux-x64` | ubuntu-latest, GCC, Python 3.12 | configure (Release/Ninja, default `MT_FC_BACKEND=cleanroom`) → build → `ctest -LE slow -j "$(nproc)"` (default/fast набор, ~33 теста, включая `level_race_ring_test` в fast-режиме; бюджет job ≤ 8 мин) → `check_deps`, `check_flags --compile-commands`, `check_symbols --platform linux` |
| `linux-arm64` | ubuntu-latest, `gcc-aarch64-linux-gnu` + `qemu-user` | cross через `cmake/toolchains/aarch64-linux.cmake` → build → `ctest -LE "slow|level"` под QEMU (`QEMU_LD_PREFIX` и `MT_RUN_PREFIX="qemu-aarch64 -L /usr/aarch64-linux-gnu"`; level-тесты исключены по метке `level` — `mtbake` под QEMU ~6–7×) → `check_deps`, `check_flags`, `check_symbols --platform linux --nm aarch64-linux-gnu-nm --objdump aarch64-linux-gnu-objdump` |
| `wasm-node` | ubuntu-latest, Emscripten 7.0.5 (`mymindstorm/setup-emsdk` v14, pin SHA), Node 24, wabt (`wasm-objdump`) | toolchain `emscripten.cmake`, default cleanroom → build → `ctest -LE slow` под Node (в WASM-сборке нет `mtbake`/level-тестов: `det_hover_fc`, `fc_sitl_unit`, `check_symbols_selftest` и др.) → `check_deps`, `check_flags --wasm`, `check_symbols --platform wasm --wasm build/wasm/mt_sim.wasm` |
| `windows-msvc` | windows-latest, MSVC через `ilammy/msvc-dev-cmd` (pin SHA), LLVM tools **20.1.8** (`llvm-nm`/`llvm-objdump`; проверка версии, при несовпадении — официальный релиз `llvmorg-20.1.8`, T-104) | configure `-DCMAKE_C_COMPILER=cl` (default cleanroom), `_CRT_SECURE_NO_WARNINGS` → build → `ctest -LE slow -j 4` (default/fast) → `check_deps`, `check_flags`, `check_symbols --platform windows` |
| `windows-clangcl-cleanroom` (T-108) | windows-latest, `ilammy/msvc-dev-cmd` (pin SHA), LLVM/clang-cl **20.1.8** + `lld-link` 20.1.8 (`llvm-nm`/`llvm-objdump`; проверка версий, при несовпадении — официальный релиз `llvmorg-20.1.8`, T-104) | configure через preset `windows-clangcl-cleanroom` (cleanroom, без betaflight) → build → `ctest -LE slow -j 4` (54 теста: 48 passed, 6 GL-зависимых skipped как в `windows-msvc`; CPU-golden и `det_*` проходят) → `check_deps`, `check_flags --compile-commands`, `check_symbols --platform windows`; build CPU sum 75,46–89,84 с / 150 задач; ~2× меньше CPU на полной сборке с SDL, чем MinGW GCC (T-103) |
| `linux-x64-slow` (T-046) | ubuntu-latest, GCC, Python 3.12; `if:` push `main` / `schedule` / `workflow_dispatch` (НЕ на PR) | configure default cleanroom → build → `ctest -L slow -j 2` (полный double-run детерминизма: `level_race_ring_test_slow`, `level_bando_test` после T-041; timeout 30 мин) → артефакт hash-логов |
| `llvmpipe-smoke` (T-047) | ubuntu-latest, GCC, Python 3.12, Mesa llvmpipe/EGL/GLX/Xvfb (`libegl1 libegl-mesa0 libgl1 libgl1-mesa-dri libglx-mesa0 mesa-utils xvfb`) | configure default cleanroom → build `mt_gl_smoke`/`mt_ref_render` → probe EGL surfaceless без X (`GL_RENDERER=.*llvmpipe`) → `xvfb-run -a ctest -R '^(mt_gl_smoke_test\|render_golden_test)$' -V` с `LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe MT_GL_REQUIRE_RENDERER=llvmpipe` (SKIP 77/не-llvmpipe = fail) → bench synthetic + `race_ring`/`bando` → артефакт `llvmpipe-smoke-logs` |
| `linux-x64-sdl` (T-112) | ubuntu-latest, GCC, Python 3.12, X11/GLX/udev dev (`libx11-dev libxext-dev libxcursor-dev libxi-dev libxfixes-dev libxrandr-dev libxrender-dev libxss-dev libxtst-dev libudev-dev libgl-dev libglx-dev libopengl-dev`) + Mesa llvmpipe/EGL/GLX/Xvfb; `if:` только `schedule` / `workflow_dispatch` (на PR/push — skipped), timeout 45 мин | init `third_party/SDL` с проверкой SHA `4efb4a0…` → configure `-DMT_ENABLE_SDL=ON -DMT_FC_BACKEND=cleanroom` → verify `platform_hid_backend_desktop.c` и `SDL_VIDEO_OPENGL_GLX`/`SDL_VIDEO_DRIVER_X11` → полная сборка → `xvfb-run -a` ctest 8 целевых тестов (`platform_hid_smoke`, `platform_hid_bench`, `mt_app_smoke`, `mt_app_gl_smoke`, `mt_app_e2e`, `mt_gl_smoke_test`, `render_golden_test`, `render_stress_scene_test`) с `LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe MT_GL_REQUIRE_RENDERER=llvmpipe MT_APP_REQUIRE_GL=1`, SKIP = fail → артефакт `sdl-desktop-logs`; run `50702552144` success (2м20с, 8/8 PASS) |

Метки CTest (T-046): `level` — все level-тесты (fast и slow; исключаются в QEMU ARM64 и
betaflight-job'ах), `slow` — только полный double-run (`ctest -L slow`). Default-набор —
`ctest -LE slow -j <N>`. В `.github/workflows/betaflight.yml` оба job'а запускают
`ctest -LE "slow|level"` (level-тесты не зависят от FC-бэкенда и покрыты в `ci.yml`, дублирование
убрано).
Каждый джоб выгружает hash-логи детерминизма (`build/<dir>/*.hashes`, `build/<dir>/det_*/*.hashes`)
артефактом `hashes-<job>`. Локальный аналог — команды из §3–§6; для ARM64 дополнительно
`qemu-aarch64` и `binutils-aarch64-linux-gnu`. Замеры/профилирование T-046 и бюджеты —
`docs/handoff/ci_testing.md`.

Локальный аналог `linux-x64-sdl` (T-112): инициализировать `git submodule update --init --depth 1
third_party/SDL` (pinned `4efb4a0…`), затем `cmake -S . -B build/linux-sdl -G Ninja
-DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc -DMT_ENABLE_SDL=ON -DMT_FC_BACKEND=cleanroom
-DPython3_EXECUTABLE="$(which python3)"`, `cmake --build build/linux-sdl` и ctest целевого набора
под `xvfb-run -a` с `LIBGL_ALWAYS_SOFTWARE=1 GALLIUM_DRIVER=llvmpipe MT_GL_REQUIRE_RENDERER=llvmpipe
MT_APP_REQUIRE_GL=1` (подробно — `docs/handoff/ci_testing.md` §11; на Windows с GCC 16.2.0 и SDL
`ctest -LE slow -j 4` — 59/59 PASS).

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
(windows-latest, **LLVM/clang-cl 20.1.8** + lld-link 20.1.8: проверка версии `clang-cl`/`lld-link`/
`llvm-nm`/`llvm-objdump`, при несовпадении — официальный релиз `llvmorg-20.1.8` в `C:\LLVM-20.1.8`,
без `choco` latest; 19.1.7 — только fallback; `ilammy/msvc-dev-cmd`, ctest 25/25,
check_deps/flags/symbols `--platform windows`); SHA submodule `77d01ba…` проверяется в обоих
job'ах. Версия LLVM 20.1.8 закреплена во всех Windows-job'ах (`betaflight-windows` и
`windows-msvc`, `windows-clangcl-cleanroom` в `ci.yml`) — T-104, T-108.
