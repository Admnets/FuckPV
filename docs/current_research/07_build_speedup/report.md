# 07 — Ускорение сборки FuckPV и зависание оптимизатора clang-cl 23 на `src/render/rr_core.c`

**Роль:** Deep Researcher
**Дата:** 2026-12-20
**Статус:** review
**Якоря:** `CMakeLists.txt`, `cmake/DeterminismFlags.cmake`, `CMakePresets.json`, `.github/workflows/ci.yml`, `.github/workflows/betaflight.yml`, `src/fc_sitl/bf_host/prepare_betaflight.cmake`, `scripts/betaflight_patchset.py`, `scripts/check_flags.py`, `src/render/rr_core.c`, `docs/DEV_SETUP.md`, `docs/ORCHESTRATOR_LOG.md` (L-133, L-134), `docs/STATUS.md` (T-093, T-095, T-103), build-каталоги в `C:\Users\Kot\AppData\Local\Temp\gigatool\build-*` (чтение)
**Рабочая папка:** `docs/current_research/07_build_speedup/`

Краткий вывод: зависание clang-cl 23.1.3 на `rr_core.c` не связано с размером файла (6748 строк): оно вызывается проходом `loop-vectorize` на 24-строчном внешнем цикле `post_update_lut` (`src/render/rr_core.c:5203-5237`) при отключённой FP-контракции (`/clang:-ffp-contract=off` и `#pragma STDC FP_CONTRACT OFF` из `cmake/mt_fp_strict.h`): на 23.1.3 `/O2` не завершился за 30 с (минимальный репро — за 90 с), тогда как `/O1` — 0,63 с, clang-cl 19.1.7 `/O2` — 0,84 с, а `#pragma clang loop vectorize(disable) interleave(disable)` (под `#if defined(__clang__)`) перед циклом — 0,78 с. Главные меры ускорения: закрепить версию clang-cl (CI сейчас на 20.1.8, но не закреплена), сделать `prepare_betaflight` идемпотентным (сейчас каждый configure перепатчивает заголовки и вызывает пересборку 106 из 110 объектов Betaflight), не создавать новый build-каталог на задачу (первый configure 58,5 с против 1,2 с повторного; SDL3 — 61–166 с CPU, 62–73 % полной сборки), использовать `MT_ENABLE_SDL=OFF` для headless-петель (configure 1,1 с, сборка 58,4 с CPU вместо 227,5 с) и только затем — ccache/sccache в CI, где шаг сборки и так 13–20 с и доминируют тесты.

---

## 1. Вопросы и рамка исследования

- **Тема:** T-103 (HR-002-PP6, вне очереди по указанию PO) — ускорение сборки проекта FuckPV на стеке CMake + Ninja + GCC MinGW / clang-cl + lld-link + MSVC/LLVM (Windows desktop, SDL3 submodule, Betaflight 4.5.1 submodule + patchset/host-HAL, Emscripten/WASM, CI `ci.yml`/`betaflight.yml`), а также отдельное расследование зависания оптимизатора clang-cl 23.1.3 на `src/render/rr_core.c`.
- **Вопросы:**
  1. Лучшие практики ускорения сборки на нашем стеке: кэширование компиляции, PCH, unity build, инкрементальность, параллелизм, гранулярность целей/субмодулей, настройки CMake/Ninja, CI-кэши; как не перекомпилировать неизменённые SDL3, Betaflight, host-HAL/патчи и не гонять `prepare_betaflight`/configure лишний раз; замеры реальных узких мест по `.ninja_log`, `build.ninja`, `CMakeCache`, `rules.ninja`, логам CI.
  2. Причина зависания clang-cl 23.1.3 на `rr_core.c`: размер/состав файла, конкретная функция/цикл, `/O2` vs `/O1`, `-ftime-report`/`-ftime-trace`/opt-bisect, 23.1.3 vs 19.1.7, влияние strict-FP-флагов из `cmake/DeterminismFlags.cmake`; варианты устранения с оценкой рисков и планом проверки.
- **Входит в рамки:** read-only анализ существующих build-каталогов в `C:\Users\Kot\AppData\Local\Temp\gigatool\`, controlled-эксперименты в отдельных временных каталогах `research-07-*`, сравнение альтернатив, план внедрения (без реализации).
- **Не входит:** правка кода, тестов, CMake, workflow, `research/`, `docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md`, чужих доков; оптимизация времени прогона тестов (только зафиксировано, что в CI доминируют тесты); продуктовые/архитектурные решения.
- **Метод:** разбор `.ninja_log` всех доступных build-каталогов (CPU-сумма и длительности задач, повторы, цели); анализ `build.ninja`/`compile_commands.json`/`CMakeCache`; замеры configure и `prepare_betaflight` в temp-каталогах; разбор шагов CI через GitHub API (`gh run view --json jobs`, `--log`); воспроизведение зависания clang-cl 23.1.3/19.1.7 и минимального репро; локализация через `-mllvm -opt-bisect-limit=N`, IR до зависящего прохода, бисекция флагов; проверка pragma-обходов на GCC, clang-cl, MSVC.

## 2. Выводы

| Вывод | Значение/факт | Источник |
|---|---|---|
| Причина зависания `rr_core.c` | Не размер файла, а `loop-vectorize` в clang-cl 23.1.3 на внешнем цикле `post_update_lut` (256 итераций × 6 итераций Ньютона) при отключённой FP-контракции | `src/render/rr_core.c:5203-5237`; §4.1; `measurements.json` |
| Размер файла не первопричина | `rr_core.c` — 6748 строк, 248 539 байт; минимальный репро ~50 строк с тем же циклом тоже не завершается за 90 с на `/O2`; clang-cl 19.1.7 компилирует полный файл `/O2` за 0,84 с, clang-cl 23 `/O1` — за 0,63 с | §4.1 |
| Триггер — strict-FP | Достаточно `/FI cmake/mt_fp_strict.h` (там `#pragma STDC FP_CONTRACT OFF`) **или** `/clang:-ffp-contract=off`; без отключения контракции (plain `/O2`) зависания нет; остальные strict-флаги по отдельности не триггерят | §4.1 |
| Рабочий обход в коде | `#pragma clang loop vectorize(disable) interleave(disable)` перед `for (i = 0; i < 256; i++)` в `post_update_lut`: полный `rr_core.c` `/O2` компилируется за 0,78 с; обязательна обёртка `#if defined(__clang__)` (иначе GCC `-Wall -Wextra -Werror` и MSVC `/W4 /WX` падают на неизвестной pragma) | §4.1, §8 |
| Рабочий обход без кода | Закрепить clang-cl 19.1.7 (проверено локально: `/O2` 0,84 с) или 20.1.8 (CI `betaflight-windows` на 20.1.8 успешно собрал `rr_core.c`); текущий CI не пинит версию LLVM — риск поломки при обновлении `windows-latest` до LLVM 23 | `.github/workflows/betaflight.yml:132-151`; CI run 50527928385 |
| Предыдущие «успешные» сборки на 23.1.3 | В `build-hr002-bf` и `build-t091-bf` в `build.ninja` для `rr_core.c.obj` вручную подменён последний флаг на `/O1`, а в `compile_commands.json` остался `/O2`; `build.ninja` изменён позже генерации. Повторный configure вернёт `/O2`, и сборка зависнет | `build-hr002-bf/build.ninja`, `compile_commands.json`, mtime; §4.1 |
| `prepare_betaflight` ломает инкрементальность | Каждый configure удаляет/копирует `bf-src` заново и перепатчивает 22 патча; патчи меняют mtime 30 файлов, включая заголовки `target.h`, `utils.h`, `pg.h`, и пересобираются 106–109 из 110 объектов `fc_sitl_bf`; `prepare` занимает 3,1–4,2 с, warm configure Betaflight — 5,2 с | `prepare_betaflight.cmake:21-24`; temp-замер; §4.2 |
| Свежий configure дорогой | Cleanroom GCC + SDL: 58,5 с (из них 57,4 с — `add_subdirectory(third_party/SDL)` и ~60 `try_compile`-проверок); повторный configure — 1,2 с; с `MT_ENABLE_SDL=OFF` — 1,1 с | temp-замеры; §7 |
| Доминанта полной Windows-сборки — SDL3 | Cleanroom MinGW GCC + SDL: 227,5 с CPU, из них SDL3 166,0 с (73 %, 267 задач); clang-cl 23 betaflight + SDL: 98,8 с CPU, SDL3 60,7 с (61 %) | `.ninja_log` build-t095-clean2, build-t091-bf |
| `MT_ENABLE_SDL=OFF` для headless | Cleanroom GCC: 150 задач, 58,4 с CPU, 8,99 с wall при `-j8` (vs 416 задач/227,5 с CPU с SDL); `ctest -LE slow` — 47,1 с, `mt_app_gl_smoke` Skipped; теряется desktop/HID-покрытие и реальное окно | temp `research-07-cfg-nosdl`; §7 |
| CI и SDL3 | `ci.yml` не инициализирует сабмодули (`submodules: false`), в логах configure предупреждение «third_party/SDL не найден»; `betaflight.yml` инициализирует только Betaflight. Поэтому CI-шаги сборки (13–20 с) не включают 267 объектов SDL3 | `ci.yml:28-44`, `betaflight.yml:24-35`; логи run 50527928371/50527928385 |
| Что реально доминирует в CI | Тесты: linux-x64 59 с, windows-msvc 54 с, wasm-node 51 с, betaflight-windows 39 с, linux-arm64 (QEMU) 221 с; шаги Build — 12–20 с, Configure — 3–11 с | CI run 50527928371/50527928385 |
| Компилятор на Windows | clang-cl (19/23) тратит в ~2 раза меньше CPU на сборку, чем MinGW GCC: 98,8 с против 227,5 с (SDL3 60,7 против 166,0; MSVC cl — 177,5 с) | `.ninja_log` build-t091-bf, build-t095-clean2, build-t088-msvc |
| ccache/sccache | Локально не установлены; ccache 4.14.4: Windows native — уровень A, clang-cl — B, GCC/Clang/MSVC — A; sccache поддерживает GCC/Clang/MSVC и GitHub Actions cache; в проекте кэша нет; внедрение требует ADR (AGENTS.md №9) и замера | внешние источники (см. §11); §3, §10 |

## 3. Альтернативы и сравнение

### 3.1. Устранение зависания `rr_core.c`

| Вариант | Эффект (замер) | Стоимость/риск | Детерминизм/гейты | Вердикт |
|---|---|---|---|---|
| Закрепить clang-cl 19.1.7 (или 20.1.8) для Windows/CI | 23.1.3: `/O2` >30 с (timeout); 19.1.7 `/O2`: 0,84 с; CI 20.1.8: job зелёный | Низкая: версия в DEV_SETUP/CI; CI сейчас не пинит LLVM | Гейт `check_flags.py` распознаёт clang-cl, `/O2` сохраняется; нужны golden/det-прогоны на закреплённой версии | **Рекомендуется как немедленная мера** |
| `#pragma clang loop vectorize(disable) interleave(disable)` в `post_update_lut` под `#if defined(__clang__)` | 23.1.3 `/O2`: 0,78 с | Малая правка `src/render/rr_core.c` (не в этой задаче); GCC/MSVC не видят pragma; цикл холодный (пересчёт LUT только при смене `k1/k2`) | `/O2` и strict-FP-флаги не меняются, `compile_commands.json` валиден для `check_flags`; проверить render golden/det и FPS | **Рекомендуется как целевой фикс** (отдельная задача) |
| `/clang:-fno-vectorize` для `rr_core.c` (или всего `render_retro`) | 23.1.3 `/O2`: 0,73 с | Меняет векторзацию всех циклов TU; возможна потеря производительности горячих циклов; правка CMake | `/O2` остаётся; `check_flags` проходит; проверить golden/FPS | Допустимо как временный CMake-обход, если pragma не принят |
| `/clang:-fno-unroll-loops` | 23.1.3 `/O2`: 0,73 с | Глобально для TU отключает разворачивание; риск для производительности | `/O2` остаётся; проверить golden/FPS | Не предпочтительно |
| `/O1` для `rr_core.c` (как в `build-hr002-bf`/`build-t091-bf`) | 0,63 с | Правка `build.ninja` вручную хрупкая; `/O1` противоречит политике «эффективный `-O2`» в `scripts/check_flags.py` (гейт смотрит `compile_commands.json`, где остался `/O2` — расхождение маскирует нарушение) | Расхождение `build.ninja` vs `compile_commands.json`; снижение оптимизации рендера | **Не рекомендуется** |
| Сменить структуру файла/разбить `rr_core.c` | Не требуется: минимальный репро ~50 строк зависает так же | Большая правка владельца `render_retro`, риск для контрактов/сборки | — | Не по причине зависания |

### 3.2. Ускорение сборки

| Практика | Ожидаемый эффект (по замерам) | Стоимость/риск | Детерминизм/проверка | Вердикт |
|---|---|---|---|---|
| Идемпотентный `prepare_betaflight` (stamp по submodule commit + патчам + скриптам) | Убирает 3–4 с configure и пересборку 106–109 BF-объектов (8–17 с CPU в логах, ~2,2 с wall при `-j8`) на каждом configure | Низкая: правка `prepare_betaflight.cmake`; нужен force-флаг и инвалидация при смене патчей/скриптов | Сверить содержимое `bf-src` с эталонной копией; `ctest` betaflight; `check_flags/deps/symbols` | **Приоритет 1** |
| Постоянные build-каталоги / не пересоздавать на задачу | Warm configure 1,2 с vs 58,5 с; SDL3/BF не пересобираются; `--target mt_app`/`MT_BUILD_TESTS=OFF` исключает тесты/инструменты (12,9 с CPU clang-cl / 26,9 с GCC) | Организационная; нельзя делить один изменяемый build-каталог между параллельными агентами (загрязнение тестов, L-133) | `ctest` в изолированном каталоге; det-хеши | **Приоритет 1** |
| `MT_ENABLE_SDL=OFF` для headless-разработки/части CI | Configure 1,1 с vs 58,5 с; CPU сборки 58,4 с vs 227,5 с (GCC); исчезают 267 объектов SDL3 | Теряются реальное окно и desktop HID (`test_platform_hid_smoke` не строится, `mt_app_gl_smoke` Skipped); **нельзя** для релизного артефакта | Прогнать `ctest -LE slow` (в temp: 47,1 с, без ошибок в выводе, 1 SKIP) | **Приоритет 1 для dev/headless** |
| clang-cl 19.1.7 вместо MinGW GCC для Windows-сборок | CPU ~2× меньше: 98,8 с vs 227,5 с (с SDL), SDL3 60,7 vs 166,0 с | Нужна валидация Windows cleanroom golden/det; меняет инструмент по умолчанию в локальных пресетах/документации | `ctest`, golden/det, `check_flags/symbols` | **Приоритет 1–2** (после проверки) |
| Обрезка SDL (`SDL_GPU/RENDER/AUDIO/CAMERA/HAPTIC/DIALOG=OFF`) | 261 vs 267 задач, 54,4 vs 60,7 с CPU clang-cl (−10 % SDL, ~5 % сборки); configure 12,8 с vs ~16,5 с | Средняя: проверить, что проект не использует отключённые API (по коду используются video/events/joystick/hidapi/thread); риск скрытых зависимостей SDL | Полный `ctest`, smoke HID/окна | Приоритет 3 |
| ccache/sccache (локально/CI) | Не замерено; потенциально кэширует SDL3/BF/MT-объекты между worktree/агентами и CI-прогонами; в CI шаг Build всего 13–20 с, поэтому выигрыш ограничен | Средняя: внешний инструмент (ADR), clang-cl у ccache — уровень B; ключи/версии компилятора, пути worktree, лимиты и политика GitHub Actions cache | Сравнить golden/det и артефакты; проверить hit/miss и что `compile_commands.json`/гейты не меняются | Приоритет 2 (после замеров и ADR) |
| PCH для собственных модулей | Низкий: модули/тесты малы (12,9–26,9 с CPU на все тесты и инструменты); SDL3 уже использует PCH (`target_precompile_headers` в `third_party/SDL/CMakeLists.txt:4046,4072`) | Средняя: взаимодействие с `/FI` и `mt_fp_strict.h`; усложнение CMake | — | Не рекомендуется на первом этапе |
| Unity build | Может сократить накладные расходы, но SDL сам отключает (`UNITY_BUILD OFF`), у нас много `static`-функций с повторяющимися именами в разных `.c`; ломает `compile_commands.json`-гейт | Высокая: коллизии символов, меняется гранулярность, per-source флаги патчей BF | — | **Не рекомендуется** |
| CI-кэш сабмодулей/`actions/cache` | Инициализация Betaflight — 5–7 с; кэш может сэкономить несколько секунд, но требует аккуратного ключа по pinned SHA | Низкая/средняя: размер, политика кэша | Проверить SHA-контроль (`betaflight.yml:24-35`) | Приоритет 3 |

## 4. Анализ/архитектура/механизмы

### 4.1. Зависание clang-cl 23.1.3 на `src/render/rr_core.c`

**Наблюдаемая картина в логах.**

- `build-t095-bf` (clang-cl 23.1.3, `C:/Program Files/LLVM/bin/clang-cl.exe`, Release, `/O2`): в `.ninja_log` 539 записей; каталог `CMakeFiles/render_retro.dir/src/render/` содержит все объекты, кроме `rr_core.c.obj`; рядом лежит `rr_core.c-a9a35d90.obj.tmp` размером 0 байт. Сравнение с `build-hr002-bf`: отсутствует ровно один объект — `rr_core.c.obj`. Прочие файлы, включая `test_rr_core.c.obj` (1,77 с), собрались.
- `build-hr002-bf` и `build-t091-bf` (тоже clang-cl 23.1.3): в `build.ninja` блок `rr_core.c.obj` имеет `FLAGS = ... /clang:-fno-lto /O1` — единственный блок с `/O1`; в `compile_commands.json` для `src/render/rr_core.c` остался `/O2`. `build.ninja` изменён позже `CMakeCache.txt` (18:42:10 vs 17:33:53 в `build-hr002-bf`; 19:09:24 vs 19:09:11 в `build-t091-bf`). В `.ninja_log` `rr_core.c.obj` скомпилирован за 718 мс (`build-hr002-bf`) и 831 мс (`build-t091-bf`). То есть в этих деревьях была ручная подмена флага после генерации; повторный configure вернул бы `/O2`.
- `build-t092-bf`, `build-t093-bf` (clang-cl 19.1.7, `/O2`): `rr_core.c.obj` собран за 1,60 с и 1,19 с соответственно.
- `T-095` в `docs/ORCHESTRATOR_LOG.md` (L-133): подтверждено, что сборка `build-t095-bf` не завершена; `T-093` сообщил о зависании и переходе на 19.1.7.

**Controlled-эксперименты** (COPY `src/render/rr_core.c` в `research-07-exp`, сборка с флагами из `build-t095-bf/build.ninja`; vcvars64; команды и точные результаты — в `measurements.json` и §Приложение):

| Опыт | Компилятор | Флаги | Результат |
|---|---|---|---|
| Базовый | clang-cl 23.1.3 | `/O1` + strict-FP | 0,63 с, obj 173 942 Б |
| Базовый | clang-cl 23.1.3 | `/O2` + strict-FP | **timeout 30 с** |
| Базовый | clang-cl 19.1.7 | `/O2` + strict-FP | 0,84 с, obj 202 602 Б |
| Базовый | clang-cl 19.1.7 | `/O1` + strict-FP | 0,67 с |
| Векторизация | clang-cl 23.1.3 | `/O2` + `/clang:-fno-vectorize` | 0,73 с |
| SLP | clang-cl 23.1.3 | `/O2` + `/clang:-fno-slp-vectorize` | timeout 15 с |
| Разворачивание | clang-cl 23.1.3 | `/O2` + `/clang:-fno-unroll-loops` | 0,73 с |
| Инлайн | clang-cl 23.1.3 | `/O2` + `/clang:-fno-inline` | timeout 20 с |
| Без LLVM-проходов | clang-cl 23.1.3 | `/O2` + `-Xclang -disable-llvm-passes` | 0,32 с |
| Pragma (оба) | clang-cl 23.1.3 | `/O2` + `#pragma clang loop vectorize(disable) interleave(disable)` перед циклом 256 | 0,78 с, obj 199 250 Б |
| Pragma только vectorize | clang-cl 23.1.3 | `/O2` + `vectorize(disable)` | timeout 15 с |
| Pragma только interleave | clang-cl 23.1.3 | `/O2` + `interleave(disable)` | timeout 15 с |

**Локализация.**

- `-mllvm -opt-bisect-limit=N` (бинарный поиск по 16 550 инстансам проходов):
  - с `/clang:-fno-inline` первый незавершающийся инстанс — `loop-vectorize on post_update_lut` (N=14066; при N=14065 сборка 0,72 с);
  - без `-fno-inline` — `loop-vectorize on rr_render_frame` (N=13906; при N=13905 — 0,83 с), куда `post_update_lut` инлайнится.
- IR до зависающего прохода (`-emit-llvm -S`, `-opt-bisect-limit=14065`, `-fno-inline`): `post_update_lut` содержит один внешний цикл `for (i = 0; i < 256; i++)`, внутренний цикл Ньютона (6 итераций) уже полностью развёрнут; в теле 6 цепочек `fdiv` + select/clamp, запись в `g_post_lut_data`.
- Исходник: `src/render/rr_core.c:5203-5237` — `static rr_status post_update_lut(float k1, float k2)`; цикл 256 итераций (строки 5208–5226), внутри 6 итераций Ньютона (5213–5221). Функция вызывается из `rr_render_frame` при смене `k1`/`k2` (строка 6390), то есть цикл холодный: LUT пересчитывается только при изменении параметров линзы и кэшируется (`g_post_lut_valid`).

**Минимальный репро и роль strict-FP.** Файл `min_lut.c` (~50 строк) с теми же глобальными переменными и циклом `post_update_lut`:

| Вариант | Результат |
|---|---|
| clang-cl 23.1.3, `/O2`, `/FI mt_fp_strict.h` + все strict-флаги | timeout 10 с и timeout 90 с |
| clang-cl 23.1.3, `/O2`, только `/FI mt_fp_strict.h` (в нём `#pragma STDC FP_CONTRACT OFF`) | timeout 6 с |
| clang-cl 23.1.3, `/O2`, только `/clang:-ffp-contract=off` | timeout 6 с |
| clang-cl 23.1.3, `/O2`, только один из остальных strict-флагов (`-fno-fast-math`, `-fno-unsafe-math-optimizations`, `-fno-associative-math`, `-fno-reciprocal-math`, `-fno-finite-math-only`, `-fno-math-errno`, `-fno-strict-aliasing`, `-fno-lto`) | 0,04 с каждый |
| clang-cl 23.1.3, `/O2` без strict-флагов и без `/FI` | 0,04 с |
| clang-cl 23.1.3, `/O1` + strict-FP | 0,03 с |
| clang-cl 19.1.7, `/O2` + strict-FP | 0,04 с |
| clang-cl 23.1.3, `/O2` + strict-FP + `-fno-vectorize` или `-fno-unroll-loops` | 0,03 с |

Вывод: достаточно отключения FP-контракции (флагом или pragma), чтобы `loop-vectorize` в clang-cl 23.1.3 ушёл в сверхдлительную работу на этом шаблоне цикла; без него компилятор быстрый. В `cmake/DeterminismFlags.cmake:13-24` оба механизма заданы для clang-cl (`/FI` + `/clang:-ffp-contract=off`), поэтому проблема воспроизводится в штатной сборке. Природа поведения — патология/баг оптимизатора LLVM 23.1.3 (точную причину внутри pass не устанавливали; быстрый поиск upstream-issue не дал однозначного совпадения — см. §11, не проверено).

**Проверка pragma на других компиляторах.** Без guard `#pragma clang loop ...`:
- GCC (MinGW) `-std=c17 -O2 -Wall -Wextra -Werror -ffp-contract=off -fno-fast-math`: `error: ignoring '#pragma clang loop' [-Werror=unknown-pragmas]`, rc=1;
- MSVC cl `/std:c17 /W4 /WX`: `warning C4068: unknown pragma 'clang'` → `error C2220`, rc=1.

С guard `#if defined(__clang__) ... #endif`: GCC rc=0, MSVC cl rc=0, clang-cl 23 `/W4 /WX` rc=0. Поэтому любой фикс с pragma обязан быть под guard.

### 4.2. Узкие места сборки по логам и каталогам

**Полные/основные локальные сборки (данные `.ninja_log`; CPU-сумма — сумма длительностей задач, wall span — только для однократных прогонов, т.к. `ninja` дописывает лог с разных запусков; на машине Ryzen 5 3600, 6 ядер/12 потоков, 16 ГБ):**

| Каталог | Конфигурация | Задач (уник.) | CPU-сумма | Wall span | Примечание |
|---|---|---|---|---|---|
| `build-t095-clean2` | MinGW GCC Release, cleanroom, SDL ON | 416 (416) | 227,5 с | 57,5 с | SDL3 267 задач / 166,0 с (73 %); app-модули+SDL 191,7 с; тесты+инструменты 26,9 с; link/custom 8,9 с |
| `build-win-final` | MinGW GCC Release, cleanroom, SDL ON | 460 (416) | 195,0 с (чистый прогон) | 49,4 с | Аналогично, SDL доминирует |
| `build-t091-bf` | clang-cl 23.1.3, betaflight, SDL ON, `rr_core` `/O1` | 555 (555) | 98,8 с | 24,8 с | SDL3 60,7 с (61 %), `fc_sitl_bf` 8,4 с, app-модули+SDL 78,9 с, тесты+инструменты 12,9 с, link/other 6,9 с |
| `build-hr002-bf` | clang-cl 23.1.3, betaflight, SDL ON | 702 (555) | 117,9 с по всем запускам | run1: 532 задачи, 97,6 с CPU / 27,0 с; run2: 135 задач, 15,0 с CPU / 3,5 с | run2 после reconfigure: 109 BF-объектов пересобраны повторно (доп. ~8,1 с CPU) |
| `build-t095-bf` | clang-cl 23.1.3, betaflight, SDL ON, свежий `/O2` | 539 (539) | 86,9 с (до зависания) | 23,3 с | Нет `rr_core.c.obj`; SDL3 53,8 с, `fc_sitl_bf` 7,6 с |
| `build-t088-msvc` | MSVC cl Release, cleanroom, SDL ON | 352 (351) | 177,5 с | n/a (лог многозапусковый) | SDL3 142,5 с (269 задач) |
| `build-wasm-final` | Emscripten Release, cleanroom | 120 (120) | 84,9 с | 21,6 с | Компиляция 23,7 с, emcc-линковка ~20 `.js` — 58,3 с; SDL3 не собирается (ветка EMSCRIPTEN) |
| temp `research-07-cfg-nosdl` | MinGW GCC Release, cleanroom, `MT_ENABLE_SDL=OFF` | 150 (150) | 58,4 с | 8,99 с (`-j8`) | `ctest -LE slow`: real 47,1 с, `mt_app_gl_smoke` Skipped, ошибок в выводе нет |

**Повторные пересборки из-за configure.** В логах видны повторные компиляции одних и тех же выходов (лог дописывается при каждом запуске ninja):

| Каталог | Лишних строк | Повторно собранные цели | Доп. CPU |
|---|---|---|---|
| `build-hr002-bf` | 147 | 109 объектов `fc_sitl_bf` (из 110), 19 mt-объектов, 5 link/lib | BF ~8,1 с |
| `build-t092-bf` | 167 | 106 объектов `fc_sitl_bf`, 21 mt-объект, 28 link/lib | BF ~16,1 с |
| `build-t088-bf-win` | 144 | 106 объектов `fc_sitl_bf`, 3 mt-объекта, 20 link/lib | BF ~8,7 с |
| `build-t093-clean` | 86 | 22 mt-объекта (45 повторов), 5 link/lib | mt ~20,7 с |
| `build-t088-clean-clang` | 323 | 264 объекта SDL3 (сборка Debug дважды), 44 mt-объекта | SDL ~72,4 с |

Проверка механизма в отдельном temp-каталоге `research-07-cfg-bf` (clang-cl 23.1.3):
- `fc_sitl_bf` собирается с нуля: 115 действий, 2,29 с wall при `-j8`; повторная сборка без изменений — 0,99 с («no work to do»).
- Warm configure Betaflight: 5,2 с; после него `ninja fc_sitl_bf` выполнил 106 компиляций (108 действий) за 2,22 с.
- Причина: `prepare_betaflight.cmake:21-24` делает `file(REMOVE_RECURSE bf-src)` и `file(COPY ...)`; `scripts/betaflight_patchset.py` применяет 22 патча, затрагивающих 30 файлов, в т.ч. заголовки `src/main/target/SITL/target.h`, `src/main/common/utils.h`, `src/main/pg/pg.h`, `src/main/build/atomic.h`, `src/main/drivers/bus.h`, `src/main/msp/msp_serial.h` и др. `ninja -t deps` показывает, что `maths.c.obj` зависит от `target.h` и `utils.h`; обновление mtime этих заголовков инвалидирует почти все 110 BF-объектов. `file(COPY)` сохраняет mtime неизменённых файлов (проверено), но пропатченные заголовки получают новый mtime при каждом configure.
- Замер `prepare_betaflight.cmake` отдельно: 3,07 с (первый прогон) и 4,15 с (повторный); копируется 147 МБ / 3820–3834 файла.

**Configure:**
- Свежий cleanroom MinGW GCC + SDL: **58,5 с**, из них 57,4 с — `add_subdirectory(third_party/SDL EXCLUDE_FROM_ALL)` (профиль CMake: множество `try_compile`/`check_include_file` ~0,9 с каждый на этой машине). Повторный configure того же каталога — 1,2 с.
- Свежий cleanroom с `MT_ENABLE_SDL=OFF`: **1,1 с**.
- Свежий betaflight clang-cl 23 (SDL инициализирован): **16,5 с**; warm betaflight configure — **5,2 с** (из них 3–4 с — повторный `prepare_betaflight`).

**CI (реальные шаги, GitHub Actions, run 50527928371 `ci` и run 50527928385 `betaflight-desktop` на `main` 8a7cf80):**

| Job | Wall | Configure | Build | Tests | Прочее (≥3 с) |
|---|---|---|---|---|---|
| `linux-x64` | 92 с | 3 с | 13 с | 59 с | Install deps 9 с |
| `windows-msvc` | 102 с | 11 с | 15 с | 54 с | checkout 7 с, msvc-dev-cmd 6 с |
| `wasm-node` | 128 с | 4 с | 19 с | 51 с | emsdk 25 с, wabt 11 с, gates 10 с |
| `linux-arm64` | 264 с | — | 20 с | 221 с (QEMU) | Install deps 14 с |
| `linux-x64-slow` | 82 с | — | 12 с | 47 с | Install deps 14 с |
| `llvmpipe-smoke` | 49 с | 3 с | 13 с | ~15 с | Mesa/EGL install 13 с |
| `betaflight-desktop` | 64 с | <3 с | 14 с | 25 с | submodule 5 с, deps 9 с |
| `betaflight-windows` | 102 с | 11 с | 17 с | 39 с | checkout 5 с, submodule 7 с, msvc-dev-cmd 6 с, gates 6 с |

Факты по CI:
- `ci.yml` и `betaflight.yml` не используют `actions/cache`/ccache/sccache; каждый job — чистая сборка.
- `ci.yml` вызывает `actions/checkout` без `submodules: recursive`; в логе `linux-x64`: «third_party/SDL не найден (submodule не инициализирован): platform_hid собирается с виртуальным бэкендом». `betaflight.yml` инициализирует только `third_party/betaflight`. Значит, CI-шаги Build (13–20 с) не содержат SDL3 и не проверяют desktop-бэкенд SDL HID/окна.
- В `betaflight-windows` лог показывает `clang version 20.1.8` / `LLD 20.1.8` (предустановленный в образе `windows-latest`; версия не закреплена, `betaflight.yml:132-151`). Сборка этим компилятором успешна.
- В `betaflight-windows` шаг Configure (11 с) включает подготовку `bf-src` (по логу: копирование ~19:10:09.756, последний патч ~19:10:10.865, итого ~1,1 с; остальное — configure и CMake-проверки).
- В `betaflight-windows` configure печатает предупреждение об отсутствующем `third_party/SDL` (как и в `ci.yml`).

### 4.3. Что можно и нельзя ускорять без потери смысла сборки

- `cmake/DeterminismFlags.cmake` задаёт строгие FP-флаги и `INTERPROCEDURAL_OPTIMIZATION OFF`; `scripts/check_flags.py` требует, чтобы **эффективный** флаг оптимизации детерминированных файлов (включая `src/render`, `src/fc_sitl`, `bf-src`) был ровно `-O2`/`/O2`, и запрещает `-ffast-math`, `-flto`, `-march=native`, `/GL` и т.п. Поэтому:
  - `/O1`-обход для `rr_core.c` — нарушение политики (даже если гейт не заметил его из-за расхождения `compile_commands.json` и `build.ninja`);
  - `-fno-vectorize`/`-fno-unroll-loops` не запрещены `check_flags.py`, но меняют кодогенерацию всего TU — нужен контроль golden/FPS;
  - pragma в `post_update_lut` не меняет ни `/O2`, ни FP-флаги, ни `compile_commands.json` и локализована на холодном цикле.
- PCH: SDL3 уже использует `target_precompile_headers` (`third_party/SDL/CMakeLists.txt:4046,4072`; в `build.ninja` есть `cmake_pch.c.obj`/`cmake_pch.cxx.obj`). Собственные цели без PCH; их вклад — 12,9 с CPU (clang-cl) / 26,9 с (GCC) на тесты+инструменты, PCH даст немного и усложнит работу с `/FI`.
- Unity build: SDL явно ставит `UNITY_BUILD OFF` (`third_party/SDL/CMakeLists.txt:463,479`); у проекта много `static`-функций с одинаковыми именами в разных файлах (например, в `rr_core.c` и соседних файлах `render_retro`), объединение TU создаст коллизии и изменит per-source флаги (у Betaflight `-w` для upstream и `/W4 /WX` для host-HAL задаются через `set_source_files_properties`). Не рекомендуется.
- Гранулярность целей: `mt_app`/`mt_sim` не требуют сборки 20+ тестов; `MT_BUILD_TESTS=OFF` убирает их полностью. В логах тесты+инструменты — 12,9 с CPU (clang-cl) и 26,9 с CPU (GCC); link-шаги — 5,5–8,9 с.
- `MT_HEADLESS=ON` уже используется в Windows-сборках, но не отключает SDL (SDL подключается при `MT_ENABLE_SDL=ON` и наличии submodule). Для headless-работы без окна/HID нужен именно `MT_ENABLE_SDL=OFF` (или `MT_HID_VIRTUAL_ONLY=ON`, что оставляет SDL для окна).
- WASM: SDL не участвует (ветка `if(EMSCRIPTEN)` в `CMakeLists.txt:111-113` выбирает web-бэкенд, `add_subdirectory(third_party/SDL)` не вызывается); узкое место — линковка ~20 `.js` через emcc (58,3 с CPU из 84,9 с). Сборка 19 с wall в CI — приемлемо; отдельных мер не предлагается.

## 7. Производительность

Сводные числа приведены в §4.2 и продублированы в `measurements.json`. Ключевые для приоритизации:

1. **Локальная полная Windows-сборка** — SDL3 73 % CPU (GCC) / 61 % (clang-cl); проектные модули и тесты заметно меньше. Отсюда два рычага: не пересобирать SDL3 (persistent build dir / cache / `MT_ENABLE_SDL=OFF`) и не тратить CPU на неполный/пересоздаваемый `bf-src`.
2. **Свежий configure** — до 58,5 с (GCC+SDL) из-за try_compile в SDL; на CI Linux configure 3 с (там SDL не инициализирован). Повторный configure 1,2 с. Значит, для локальных агентов выгодно переиспользовать build-каталог или отключать SDL в headless-пресете.
3. **`prepare_betaflight`** — 3–4 с configure + 106–109 пересобранных BF-объектов (8–17 с CPU) на каждый configure; на CI это скрыто в configure/build, но на локальной итерации заметно.
4. **Выбор компилятора** — clang-cl (~99 с CPU) вдвое дешевле GCC (~227 с CPU) на полной сборке с SDL; MSVC cl (~178 с CPU) между ними.
5. **CI** — Build 12–20 с, Configure 3–11 с; основное время занимают тесты (25–221 с), поэтому кэширование компиляции в CI даст ограниченный выигрыш по общему времени job'а; основной эффект — стабильность и сокращение шага Build.

## 8. Детерминизм и надёжность

- **strict-FP:** `cmake/DeterminismFlags.cmake` для clang-cl задаёт `/FI mt_fp_strict.h`, `/clang:-ffp-contract=off`, `-fno-fast-math`, `-fno-unsafe-math-optimizations`, `-fno-associative-math`, `-fno-reciprocal-math`, `-fno-finite-math-only`, `-fno-math-errno`, `-fno-strict-aliasing`, `-fno-lto`, `/O2`; `INTERPROCEDURAL_OPTIMIZATION OFF`. `scripts/check_flags.py` проверяет эффективный `/O2` и обязательные флаги для `src/core`, `src/fc_sitl`, `src/render`, `src/ui/camera`, `src/app/video_link.c`, `bf-src`.
- **Зависание и strict-FP:** триггер — именно отключение FP-контракции (часть политики детерминизма). Нельзя «лечить» снятием strict-флагов или включением `-ffast-math`: это нарушит детерминизм и гейты. Допустимые обходы (pin компилятора, pragma на холодном цикле, `-fno-vectorize`) сохраняют strict-FP.
- **Pragma и результат:** `#pragma clang loop vectorize(disable) interleave(disable)` отключает только векторизацию/интерливинг одного цикла; FP-флаги и порядок вычислений в цикле не меняются (Ньютон остаётся последовательным, 6 итераций). Ожидается бит-в-бит тот же LUT; это нужно подтвердить полным `ctest`, golden-рендерами и `det_*`-хешами (в исследовании не запускалось, т.к. код не правился).
- **`/O1`-обход:** опасен не только снижением оптимизации, но и расхождением `build.ninja` и `compile_commands.json`: `check_flags.py` проверяет `compile_commands.json`, поэтому ручная правка `build.ninja` маскирует нарушение. Любая правка флагов должна идти через CMake, чтобы оба артефакта совпадали.
- **CI-версия LLVM не закреплена:** `ci.yml`/`betaflight.yml` используют предустановленный LLVM или `choco install llvm` (fallback). Сейчас `betaflight-windows` работает на 20.1.8; при обновлении образа до 23.1.3 job зависнет на `rr_core.c` (или упадёт по timeout 40 минут). Закрепление версии — вопрос воспроизводимости и надёжности CI.
- **Общие build-каталоги:** в `docs/ORCHESTRATOR_LOG.md` L-133 зафиксировано, что параллельная работа с общим build-каталогом загрязняла `det_hover/det_step/det_hover_fc`; следовательно, ускорение через общий каталог недопустимо без изоляции тестов. Правильная схема — отдельный build-каталог на агента/ветку + общий read-only/кэш (ccache/sccache) или последовательная работа.
- **Кэш компиляции:** при внедрении ccache/sccache ключ должен учитывать версию компилятора, флаги, архитектуру и (для clang-cl) путь/окружение; иначе возможны ложные хиты и нарушение детерминизма/гейтов. `check_flags.py`/`check_symbols.py` продолжают работать по сгенерированным `compile_commands.json`/бинарникам; кэш не должен подменять генерацию `compile_commands.json`.

## 9. Риски

| Риск | Вероятность | Влияние | Смягчение |
|---|---|---|---|
| Обновление `windows-latest` до LLVM 23.1.3 ломает `betaflight-windows` (зависание `rr_core.c`) | Средняя (сейчас 20.1.8, версия не пинится) | Высокое: job висит до timeout 40 мин | Закрепить LLVM/clang-cl 19.1.7 или 20.1.8 в `betaflight.yml`/`ci.yml`/DEV_SETUP; проверять `clang-cl --version`; добавить pragma-фикс |
| Pragma `#pragma clang loop` ломает GCC/MSVC (`-Werror`/`/WX`) | Высокая без guard (проверено) | Среднее: красные сборки cleanroom/MSVC | Обязательный `#if defined(__clang__)`; проверка на GCC, clang-cl 19/23, MSVC |
| Pragma меняет результаты рендера/детерминизм | Низкая (FP-флаги не меняются) | Высокое при регрессии | Полный `ctest -LE slow`, `ctest -L slow`, golden-рендеры, `det_*`; сравнение хешей до/после |
| Идемпотентный `prepare_betaflight` пропустит изменение/оставит устаревший `bf-src` | Средняя | Среднее/высокое (скрытая порча FC) | Stamp по SHA сабмодуля + содержимому всех патчей + скриптов; флаг принудительной подготовки; тест на изменение патча; сравнение содержимого `bf-src` с эталонной копией; `ctest` betaflight |
| `MT_ENABLE_SDL=OFF` попадёт в релизную сборку или CI, где нужен desktop HID/окно | Средняя | Высокое (неполный продукт/потеря покрытия) | Отдельный явный preset/имя (например, `windows-headless-nosdl`); запрет в release-job/артефактах; отдельный job при необходимости |
| ccache/sccache: ложные хиты, несовместимость clang-cl (уровень B), раздувание кэша, политика GitHub Actions cache | Средняя | Среднее | ADR на инструмент; ключи с версией компилятора/флагами/ОС; замер hit/miss; проверка golden/det; не делиться кэшем между разными компиляторами; лимит размера |
| Обрезание SDL-подсистем меняет поведение/ломает сборку | Средняя | Среднее | Не делать в первой волне; если делать — отдельный эксперимент с полным ctest и smoke HID/окна |
| Переиспользование одного build-каталога параллельными агентами | Высокая (уже было, L-133) | Среднее: ложные падения тестов | Отдельный build-каталог на агента/ветку; общий только неизменяемый кэш |
| Замеры сделаны на одной машине с возможной фоновой нагрузкой | Высокая | Среднее (числа CPU-суммы устойчивее wall) | Для wall-замеров фиксировать `-j` и отсутствие параллельных сборок; ориентироваться на CPU-сумму и число задач; повторить на CI |

## 10. Рекомендации и план проверки/внедрения

> Рекомендации — вход для решения оркестратора/product-owner, а не само решение. Код, CMake, workflow и `docs/` вне этой папки не изменялись.

### 10.1. Приоритизированный план

| Шаг | Мера | Ожидаемый эффект | Стоимость/риск | Как проверить |
|---|---|---|---|---|
| P0-1 | Закрепить версию LLVM/clang-cl для Windows-сборок и CI (кандидат — 19.1.7, проверен локально; 20.1.8 — текущий CI; либо 23.1.3 после P0-2) | Убирает зависание `rr_core.c` и неожиданные поломки от обновления образа | Низкая: workflow/DEV_SETUP; версия компилятора в кэш-ключе | `clang-cl --version` в логе; `betaflight-windows`/локальная сборка; `check_flags/symbols/deps`; `ctest`; golden/det |
| P0-2 | Целевой фикс `post_update_lut`: `#if defined(__clang__)` + `#pragma clang loop vectorize(disable) interleave(disable)` перед циклом 256 | clang-cl 23 `/O2`: 0,78 с вместо зависания; `/O2` и strict-FP сохранены | Малая правка `src/render/rr_core.c` (отдельная задача владельцу); проверить, что цикл не горячий (он холодный) | Компиляция 23 `/O2` `<1 с`; `check_flags`; GCC/MSVC/clang-cl 19/23 с `/WX`; полный `ctest -LE slow` + `-L slow`; golden/SSIM и det-хеши; при желании bench FPS |
| P0-3 | Убрать зависимость от ручных правок `build.ninja` (`/O1`) и проверить существующие build-каталоги | Устраняет скрытое расхождение с `compile_commands.json` и сюрприз при reconfigure | Организационная | `git diff`/`git status` build-каталогов не в репо; `check_flags` по `compile_commands.json`; повторный configure + сборка |
| P1-1 | Сделать `prepare_betaflight` идемпотентным: stamp-файл с хешем `git -C third_party/betaflight rev-parse HEAD`, всех `src/fc_sitl/patches/*.patch`, `prepare_betaflight.cmake`, `scripts/betaflight_patchset.py`; при совпадении — не удалять/не копировать/не патчить `bf-src`; предусмотреть force-режим | −3–4 с configure; 0 вместо 106–109 пересобранных BF-объектов на warm configure (в логах 8–17 с CPU) | Средняя: CMake/скрипт; ошибка stamp = устаревший `bf-src` | Warm configure и `ninja` после него: 0 BF-компиляций; изменить патч → подготовка срабатывает; хеш содержимого `bf-src` совпадает со свежей копией; `ctest` betaflight; `check_flags/symbols/deps` |
| P1-2 | Зафиксировать правило: постоянный build-каталог на рабочее пространство/ветку (или переиспользуемый кэш), не создавать новый temp-build на каждую задачу; для быстрой итерации использовать `--target mt_app`/`mt_sim` и `-DMT_BUILD_TESTS=OFF` | Configure 1,2 с вместо 58,5 с; отсутствие пересборки SDL3/BF; экономия тестов/инструментов 12,9–26,9 с CPU | Низкая/организационная; нельзя делить каталог между параллельными агентами | Время configure/build до/после; `ctest` в изолированном каталоге; det-хеши |
| P1-3 | Добавить/задокументировать headless-preset `MT_ENABLE_SDL=OFF` (например, для локальной итерации и job'ов без окна/HID) | Configure 1,1 с; CPU 58,4 с вместо 227,5 с (GCC); −267 объектов SDL3 | Средняя: теряется desktop HID/окно; не для релиза | Сборка и `ctest -LE slow` в temp-сборке; проверить список пропущенных тестов; убедиться, что релизный job использует `MT_ENABLE_SDL=ON` |
| P1-4 | Оценить перевод локальных Windows-сборок cleanroom на clang-cl 19.1.7 (вместо MinGW GCC) | ~2× меньше CPU (99 с vs 227 с с SDL); быстрее configure/линковка? | Средняя: нужна валидация golden/det на Windows cleanroom clang-cl; изменить пресеты/документацию | `ctest`, golden/det, `check_flags/symbols`, сравнение с GCC/MSVC |
| P2-1 | Пилот ccache/sccache (после ADR): локально для начала, затем CI с `actions/cache` (SAH-pinned actions, ключ с ОС/компилятором/флагами) | Кэш SDL3/BF/MT-объектов между worktree/CI; потенциально сокращение шага Build в CI (13–20 с) | Средняя: внешний инструмент, clang-cl у ccache — B; безопасность и политика кэша | Замер hit/miss и времени Build; сравнение артефактов/golden/det; `check_flags`; повтор на чистом кэше |
| P2-2 | Опционально: CI-кэш сабмодуля Betaflight / оптимизация установки зависимостей | 5–7 с на job | Низкая | Проверить pinned SHA и `betaflight.yml` |
| P3-1 | Опционально: обрезка SDL (`SDL_GPU/RENDER/AUDIO/CAMERA/HAPTIC/DIALOG=OFF`) или предсобранный SDL | ~6 с CPU SDL (10 %) / configure −4 с | Средняя: проверить API и полный `ctest`; предсобранный SDL — отдельный артефакт/ADR | Полный `ctest`, smoke HID/окна; замер `.ninja_log` |
| P3-2 | Не внедрять PCH для своих целей и unity build на первом этапе | Избегает рисков коллизий и поломки гейтов | — | — |

### 10.2. Порядок проверки функционала и детерминизма (для любого шага)

1. Зафиксировать базовую линию на неизменённой машине: `cmake --build` с известным `-j`, CPU-сумму и число задач из `.ninja_log`, `ctest --test-dir <build> -LE slow -j N`, `ctest -L slow -j 2`, золотые рендеры и `det_*`-хеши.
2. После изменения повторить те же команды и сравнить: `ctest` без падений; golden/SSIM и `*.hashes` не изменились; `scripts/check_flags.py --compile-commands <build>/compile_commands.json`, `scripts/check_symbols.py --build-dir <build> --platform windows|linux`, `scripts/check_deps.py --root . --modules modules.json` — OK.
3. Для clang-cl-фикса `rr_core.c` отдельно проверить компиляцию на 19.1.7, 20.1.8/23.1.3, GCC и MSVC (если применимо), время `rr_core.c.obj` и отсутствие предупреждений при `/W4 /WX`, `-Wall -Wextra -Werror`.
4. Для `prepare_betaflight`: сравнить SHA-256 содержимого `bf-src` после stamp-пропуска и после принудительной полной подготовки (должны совпасть), проверить, что изменение любого патча/сабмодуля сбрасывает stamp.
5. Для `MT_ENABLE_SDL=OFF` и SDL-обрезки: явно перечислить, какие тесты исчезли/стали SKIP, и убедиться, что релизный артефакт собирается с `MT_ENABLE_SDL=ON` и проходит smoke/GL/e2e.
6. Для ccache/sccache: прогнать с пустым и заполненным кэшем, сравнить время и артефакты; проверить, что смена флагов/компилятора даёт промах кэша, а не ложный хит.

### 10.3. Открытые вопросы (на решение оркестратора/PO)

1. Какую версию LLVM/clang-cl закрепить как эталонную для Windows и CI — 19.1.7 (проверена локально), 20.1.8 (текущий CI) или 23.1.3 после pragma-фикса? Нужен ли отдельный ADR/запись в DEV_SETUP?
2. Принимаем ли целевую правку `post_update_lut` с guarded pragma (отдельная задача владельцу `render_retro`), или достаточно закрепить компилятор? Если правка — кто и когда прогонит полный набор golden/det на всех компиляторах?
3. Допустимо ли добавить headless-preset `MT_ENABLE_SDL=OFF` в `CMakePresets.json`/DEV_SETUP и использовать его в каких-либо CI-job'ах (с потерей desktop HID/GL-покрытия)?
4. Согласуем ли идемпотентность `prepare_betaflight` (stamp/SHA, force-флаг, поведение при ручных правках `bf-src`)? Кто владелец изменения (CMake/host-HAL)?
5. Разрешаем ли внешний инструмент кэширования (ccache или sccache) — требуется ли ADR по AGENTS.md №9, какой бэкенд кэша в CI (локальный/GitHub Actions) и политика для PR из форков?
6. Нужно ли переводить локальные Windows cleanroom-сборки (и/или CI `windows-msvc`) с MinGW GCC/MSVC на clang-cl 19.1.7 ради ~2× меньшего CPU, и кто валидирует golden/det на этом компиляторе?
7. Нужно ли (в рамках отдельной задачи) инициализировать SDL в CI или добавить job с `MT_ENABLE_SDL=ON`, чтобы CI проверял реальный desktop-бэкенд? Сейчас CI его не собирает; это вопрос покрытия, а не только скорости.
8. Устраивает ли ограничение эффекта кэширования в CI (шаг сборки 13–20 с против тестов 25–221 с), или цель T-103 — в первую очередь локальная скорость? Для общего времени CI потребуется отдельная задача по тестам (вне рамок).

## 11. Источники

**Проверенное:**
- Репозиторий `FuckPV`, `main` 8a7cf80: `src/render/rr_core.c:5203-5237` (функция `post_update_lut`, цикл 256×6), `src/render/rr_core.c:6367-6652` (`rr_render_frame`, вызов `post_update_lut` на строке 6390); размер 6748 строк / 248 539 байт (файл на диске, CRLF).
- `cmake/DeterminismFlags.cmake:1-54` — флаги `mt_deterministic`, `INTERPROCEDURAL_OPTIMIZATION OFF`; `cmake/mt_fp_strict.h` — `#pragma STDC FP_CONTRACT OFF` для `__clang__` и `#pragma fp_contract(off)` для MSVC.
- `scripts/check_flags.py` (docstring и `OPT_RE`/`DET_PATTERNS`) — требование эффективного `-O2`/`/O2` и strict-флагов для детерминированных файлов, включая `src/render` и `bf-src`.
- `CMakeLists.txt:72-87` (генерация каталога шейдеров), `103-179` (SDL3 и бэкенды `platform_hid`/`mt_window_sdl`), `216-475` (Betaflight, `execute_process` `prepare_betaflight`, `fc_sitl_bf`), `554-583` (`mt_app`), `628-1331` (тесты и COST).
- `src/fc_sitl/bf_host/prepare_betaflight.cmake:21-24` (`file(REMOVE_RECURSE)`/`file(COPY)`), `27-48` (патчи); `scripts/betaflight_patchset.py` — применение патчей и нормализация; `src/fc_sitl/patches/*.patch` — 22 патча, затрагивают 30 файлов, в т.ч. заголовки `target.h`, `utils.h`, `pg.h`.
- `third_party/SDL/CMakeLists.txt:463,479` (`UNITY_BUILD OFF`), `4046,4072` (`target_precompile_headers`).
- `CMakePresets.json` (preset'ы `windows-clangcl`, `linux-gcc`, `headless`, `wasm-release` и др.); `docs/DEV_SETUP.md` §3, §3.1 (команды и ожидания, clang-cl 19+).
- `.github/workflows/ci.yml` (jobs `linux-x64`, `linux-arm64`, `wasm-node`, `windows-msvc`, `linux-x64-slow`, `llvmpipe-smoke`; отсутствие `submodules` и `actions/cache`); `.github/workflows/betaflight.yml` (инициализация только `third_party/betaflight`; unpinned LLVM; строки 132–151).
- Локальные build-логи (только чтение): `C:\Users\Kot\AppData\Local\Temp\gigatool\build-t095-clean2`, `build-win-final`, `build-t091-bf`, `build-hr002-bf`, `build-t095-bf`, `build-t088-msvc`, `build-wasm-final`, `build-t092-bf`, `build-t093-bf`, `build-t093-clean`, `build-t088-bf-win`, `build-t088-clean-clang` — `.ninja_log`, `build.ninja`, `CMakeCache.txt`, `compile_commands.json`, `CMakeFiles/rules.ninja`, наличие/размеры объектов.
- Controlled-эксперименты 2026-12-20 в `C:\Users\Kot\AppData\Local\Temp\gigatool\research-07-exp`, `research-07-cfg-clean`, `research-07-cfg-clean2`, `research-07-cfg-nosdl`, `research-07-cfg-bf`, `research-07-cfg-sdltrim`, `research-07-bftest` (команды и результаты — в `measurements.json`; скрипты — `research-07-analysis/*.py` в temp): замеры компиляции clang-cl 23.1.3/19.1.7, opt-bisect, минимальный репро, pragma-варианты, GCC/MSVC-проверки, configure/prepare, инкрементальная сборка, `MT_ENABLE_SDL=OFF`, обрезка SDL.
- CI на GitHub Actions (`kotik-1337/FuckPV`): run `50527928371` (`ci`, 2026-12-19, main 8a7cf80) — шаги и длительности; run `50527928385` (`betaflight-desktop`) — шаги, версия `clang version 20.1.8` / `LLD 20.1.8`, лог configure с предупреждением об отсутствующем `third_party/SDL`.
- Внешние источники (дата обращения 2026-12-20):
  - https://ccache.dev/platform-compiler-language-support.html — ccache 4.14.4, уровни поддержки: Windows native A, GCC A, Clang A, MSVC A, clang-cl B.
  - https://github.com/mozilla/sccache — sccache: поддержка gcc/clang/MSVC и GitHub Actions cache (по описанию репозитория).
  - https://llvm.org/docs/Vectorizers.html — Loop Vectorizer и флаг `-fno-vectorize` (подтверждает контекст, но не сам баг 23.1.3).
  - https://cmake.org/cmake/help/latest/command/target_precompile_headers.html — `target_precompile_headers` (PCH).

**Не проверено (оценка/предположение):**
- Точная внутренняя причина патологического времени `loop-vectorize` в LLVM 23.1.3 (какая именно эвристика/цикл стоимости зацикливается) не локализована; установлен только факт: проход `loop-vectorize` на `post_update_lut` не завершается за 30/90 с при отключённой FP-контракции, и его устраняют `-fno-vectorize`, `-fno-unroll-loops` или оба pragma. Проверка: upstream-issue/минимальный IR-репро и запуск `opt -passes=loop-vectorize` с `-debug`/`-time-passes` (требует сборки/отладочных символов LLVM).
- Оценка выигрыша ccache/sccache (не замерялась — инструменты не установлены): предполагается высокая доля попаданий для SDL3/Betaflight между worktree и CI-прогонами, но в CI шаг Build всего 13–20 с, поэтому общий выигрыш ограничен; фактический процент хитов нужно измерить в пилоте.
- Оценка влияния pragma на производительность рендера: цикл `post_update_lut` вызывается только при смене `k1`/`k2` (`g_post_lut_valid`), поэтому влияние на FPS ожидается нулевым; требует подтверждения bench-прогоном `mt_gl_smoke --bench`/`mt_app` на целевой конфигурации.
- Предположение, что правка `prepare_betaflight` не изменит результат патч-сета при пропуске подготовки: подтверждается логикой stamp по содержимому, но требует проверки сравнением `bf-src` и полным `ctest` betaflight.
- Оценка SDL-обрезки по подсистемам сделана по `SDL_*` API в `src/` и замеру сборки SDL3-static в temp (без полной сборки/тестов проекта с обрезанным SDL) — требует полного прогона.
- Влияние clang-cl 19.1.7 на Windows cleanroom golden/det не проверялось (в логах есть только clang-cl 23/19.1.7 betaflight и Debug clang-cl cleanroom); требуется отдельный прогон.

## Приложение

- `measurements.json` — машиночитаемая выжимка: параметры среды, сводка по build-каталогам, замеры configure/prepare, controlled-эксперименты `rr_core.c` и минимального репро.
- Воспроизведение ключевых экспериментов: см. `measurements.json` → `commands`; скрипты лежат в `C:\Users\Kot\AppData\Local\Temp\gigatool\research-07-analysis\` (вне репозитория), исходники минимального репро — в `research-07-exp\min_lut.c`, `min_guard.c`.
- По регламенту Deep Researcher изменения ограничены `docs/current_research/07_build_speedup/**` и строкой в `docs/current_research/README.md`; код, CMake, workflow, `research/`, `docs/STATUS.md`, `docs/ORCHESTRATOR_LOG.md` не изменялись. Временные каталоги `research-07-*` и существующие build-каталоги в `%TEMP%\gigatool` использовались только для чтения/экспериментов; исходные build-каталоги не изменялись.
