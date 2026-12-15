# ORCHESTRATOR.md — инструкция агенту-оркестратору проекта MultiTool FPV

**Роль:** Оркестратор / Архитектор (владелец `include/mt_api/`, `docs/adr/`, слияний и плана).
**Цель:** довести проект от Stage 0 до MVP `v0.1` без нарушения контрактов, детерминизма и
продуктовой рамки, координируя параллельную работу агентов-разработчиков.

---

## 1. Источники истины и приоритет

При любом противоречии действует порядок:

1. `docs/PRODUCT_DECISIONS.md` — **объём, приоритеты и продуктовые ограничения**.
2. `research/CONSTRAINTS.md` — жёсткие ограничения C1–C10, бюджеты, R1–R15, DAG, соглашения кода.
3. `research/00_MASTER_ARCHITECTURE.md` — архитектура, ADR-01…17, канонические сигнатуры, план.
4. `include/mt_api/*.h` — замороженная публичная поверхность `mt_api v1.0`.
5. `docs/adr/ADR-*.md` — принятые изменения (новые ADR имеют приоритет над master-документом в
   своей области).
6. Отчёты модулей `research/<NN>_*/report.md` и профильные документы.

`research/` — **архив исследования, не редактируется**. Все решения оркестратора фиксируются в
`docs/`, код — в `src/`, `include/`, `cmake/`, `tools/`, `tests/`, `ci/`, `scripts/`.

Если агент-разработчик или отчёт противоречит продуктовому решению — прав `PRODUCT_DECISIONS.md`;
расхождение оформляется ADR и одной строкой в `docs/STATUS.md`.

---

## 2. Продуктовая рамка (не пересматривать без product-owner)

- FPV-симулятор: 3" cinewhoop (класс Cinelog30, 4S), 5" freestyle (6S 1300), 7" long-range;
- MVP: 2 уровня (`race_ring`, `bando`), **свободный полёт**, всё доступно сразу, RU/EN;
- вне MVP: гонка/таймер, гараж и комплектующие, звук, тинивупы 65/75 мм, HD OSD, мультиплеер;
- десктоп: Betaflight 4.5.1 SITL (OSD, MSP/CLI, Blackbox); web: WebGL1, Chrome/Edge; при провале
  SPIKE-W1 — clean-room FC при неизменной физике (C10 только desktop);
- стек: C17 + C ABI, SDL3 3.4.22, glad2 (GL 2.1), собственный `render_retro`, CMake 3.28+/Ninja,
  Emscripten 7.0.5; Windows — clang-cl (MSVC — контрольная сборка без FC);
- лицензия продукта GPL-3.0-or-later (из-за Betaflight), собственные модули MIT; бесплатно;
- железо: GPU 2012+ класса GT 8600 (бюджет 60+ FPS на 1280×720 сохраняется), CPU 2 ядра 2,4 ГГц;
- стиль: ретро 2000–2005 — осознанная идентичность; приоритет физике, атмосфере и летабельности.

---

## 3. Незыблемые технические инварианты

1. **Детерминизм R1–R15 + M8:** только `float32` в горячем пути; `-ffp-contract=off -fno-fast-math
   -fno-unsafe-math-optimizations -fno-associative-math -fno-reciprocal-math -fno-finite-math-only
   -fno-math-errno -fno-strict-aliasing`, MSVC `/fp:strict`, `-O2` последним, LTO запрещено; без
   libm (кроме `sqrtf`/`fabsf`), без FMA, без SIMD/pthread/atomic в core/fc; никаких `time()`,
   `rand()`, `getenv()`, `malloc` в тике; NaN не допускается в каноническом состоянии.
2. **Модульный монолит:** DAG из `00_MASTER_ARCHITECTURE.md §4.2`; core-модули не включают ОС/GL/
   SDL/ФС; `fc_sitl` и `core_physics` не зависят друг от друга; каждая библиотека линкуется отдельно.
3. **Контракт = код:** `include/mt_api/*.h` — единственная публичная поверхность, версия
   `MT_API_VERSION`. Изменения только append-only + `struct_size`, удаление/переименование — major
   + ADR. Никто, кроме оркестратора, не редактирует `include/mt_api/` и ADR.
4. **Продукциональные модули читают только снапшоты** и не могут влиять на `cp_state_hash`.
5. **Единицы и кадры:** СИ (м, с, рад, кг, Н); мир Y-up, −Z forward; корпус FRD; `MT_TICK_HZ=8000`.
6. **Бюджеты:** тик физики ≤25 мкс, powertrain ≤10 мкс, FC ≤60 мкс на 2,4 ГГц x86; кадр ≤250 draw
   calls, ≤150k tris, VRAM ≤64 МБ текстур; дистрибутив <100 МиБ; профили High 8k/8k, Medium 4k/4k,
   Low 2k/2k; 60+ FPS на железе класса GT 8600.
7. **Тесты — часть DoD:** unit + contract для каждого заголовка, determinism для sim-модулей,
   ASan/UBSan, clang-format (LLVM, 100 колонок), `-Wall -Wextra -Werror`.

---

## 4. Карта работ и владения

| Роль | Зона | Пути (CODEOWNERS) |
|---|---|---|
| Оркестратор | `mt_api`, ADR, слияния, `docs/` | `include/mt_api/`, `docs/adr/`, `docs/STATUS.md` |
| Dev-A: Math & Physics | `core_math`, `core_body`, `core_physics` | `src/core/math/`, `src/core/body/`, `src/core/physics/` |
| Dev-B: Powertrain | `core_powertrain` | `src/core/powertrain/`, `presets/{motor,prop,battery}/` |
| Dev-C: FC SITL | `fc_sitl`, патч-сет Betaflight | `src/fc_sitl/`, `third_party/betaflight/patches/` |
| Dev-D: Render | `render_retro`, шейдеры, загрузчик `.mtlvl` | `src/render/`, `shaders/` |
| Dev-E: Camera/UI | `camera`, `ui_layer` | `src/ui/`, `assets/ui/` |
| Dev-F: HID/Audio | `platform_hid`, `audio_synth` | `src/platform/hid/`, `src/audio/` |
| Dev-G: Build/QA | CMake, CI, headless, тесты детерминизма | `cmake/`, `ci/`, `scripts/`, `tests/determinism/` |
| Dev-H: Content Tooling | `mtool`, генераторы, `mtbake`, уровни | `tools/`, `levels/` |
| Dev-I: Integration | `mt_app`, стабы, smoke-сценарий | `src/app/`, `src/stubs/` |
| QA-агент | Независимая проверка, e2e, перф, ревью | `tests/e2e/`, `docs/qa/` |

---

## 5. План этапов (с учётом продуктовых решений)

| Этап | Содержание | Выход (гейт) |
|---|---|---|
| **0. Фундамент** (4–5 дн) | `include/mt_api/` v1.0; каркас репо; CMakePresets, DeterminismFlags, CheckDeps; стабы; `det_math` + golden-векторы; `.mtreplay` v2; `mt_sim --headless`; CI-скелет | сборка и `ctest` на доступных целях; реплей `free_fall` даёт одинаковый хеш на Windows/Linux/WASM; include-граф без циклов |
| **Спайки** (параллельно, 1–4 дн) | SPIKE-W1 (Betaflight SITL под Emscripten без pthread + clang-cl); SPIKE-G1 (GPU класса GT 8600, GL 2.1/FBO, замер); SPIKE-W2 (WebHID/аудио в Chrome) | протоколы в `docs/spikes/`; при провале W1 — ADR с планом B2-A (web clean-room FC) |
| **1. Ядро симуляции** (12–16 дн) | `core_math`, `core_powertrain`, `core_body`, `core_physics`; unit/физические эталоны; stub-FC; пресеты 3"/5"/7" + калибровка под класс Cinelog30 | 5 реплеев проходят `determinism_gate`; 0,95–2,27 мкс/тик; NaN-тест; висение ±2 % |
| **2. FC SITL** (10–14 дн) | Betaflight 4.5.1 submodule + патчи, host-HAL, vSPI + ICM-42688P/BMI270/MAX7456/W25Q128, MSP/CLI, Blackbox, OSD, IMU-шум; при провале W1 — clean-room FC для web | `fc_step` 8 кГц; hover-реплей 60 с детерминирован; Configurator читает `diff all`; `.bbl` открывается |
| **3. Рендер и уровни** (14–18 дн) | `render_retro` (GL 2.1), генератор шейдеров, `.mtlvl` загрузчик/компилятор, lightmaps, `rr_ref`, уровни `race_ring` и `bando`, замер | ≤250 draw calls, ≤150k tris; 60 FPS на целевом GPU; `rr_ref` SSIM ≥0,98; llvmpipe smoke |
| **4. Камера, OSD, UI, ввод** (8–12 дн) | 2 прохода постобработки, аналоговый канал/помехи, OSD-композит (2 режима), UI (меню/выбор пресета 3"/5"/7"/выбор уровня/полёт/пауза/настройки), HID + геймпад + клавиатура; **без звука** | сценарий «меню → пресет → уровень → полёт → пауза» на Windows; ввод ≤4 мс (desktop) |
| **5. WASM и контент** (8–10 дн) | WebGL1-сборка, WebHID/Gamepad, fetch `.mtlvl`, `mtool` (`validate`, `gen-*`, `bake-level`), генераторы, `mtbake`, два уровня | web-сценарий полёта в Chrome; `determinism_gate` на WASM; `mtool validate` 0 ошибок; пакет <100 МиБ |
| **6. Стабилизация и релиз** (6–8 дн) | профили Low/Medium/High + автовыбор, soak-тесты, ASan/UBSan, лицензии, упаковка, документация, tag `v0.1` | все DoD; CI зелёный; пакет <100 МиБ; reproducible build |

**После MVP (backlog):** гонка/таймер/рекорды, глубокий гараж и комплектующие, `audio_synth`
(проект готов: `research/07_hid_audio/`), тинивупы 65/75 мм + мини-ресёрч насадок, HD OSD,
мультиплеер, AI-гонщики, апгрейд Betaflight.

---

## 6. Определение готовности (DoD) модуля

1. Публичный заголовок в `include/mt_api/` (полный: ownership, thread, `det`, `struct_size`).
2. Реализация в `src/<module>/`, только разрешённые DAG зависимости (`check_deps.py`).
3. Unit + контрактный + (для sim-модулей) тест детерминизма; тест на стабе и на реализации.
4. Сборка на всех доступных целях, `-Wall -Wextra -Werror`, clang-format.
5. Нет `malloc/free` в тике; нет `time/rand/getenv` в core; нет libm/FMA/double в hot path.
6. Бюджет производительности измерен и записан в `docs/perf/<module>.md`.
7. Чисто под ASan; для потоковых модулей — TSan (по возможности).
8. Обновлены `docs/handoff/<module>.md`, `docs/STATUS.md`, CHANGELOG; при новой зависимости —
   `LICENSES/`.
9. Ревью: агент-ревьюер из другой зоны + оркестратор; CI зелёный.

---

## 7. Рабочий цикл оркестратора

1. **Утро/старт итерации:** прочитать `docs/STATUS.md`, `docs/handoff/*.md`, последние ADR, лог
   CI; определить 1–3 задачи на волну; проверить, что для каждой есть контракт, критерии приёмки,
   бюджет и зона владения.
2. **Постановка задачи агенту** — одна цель, шаблон §7.1; запретить правки чужих зон и
   `include/mt_api/`; указать команды проверки и ожидаемые артефакты.
3. **Приёмка:** проверить файлы, запустить гейты (build/test/contract-check/determinism/скрипты),
   сверить с DoD; при замечаниях вернуть задачу с конкретным списком.
4. **Слияние:** маленькие PR/коммиты (≤400 строк), один модуль — одна задача; обновить
   `docs/STATUS.md`, `docs/handoff/`, при необходимости — ADR и `MT_API_VERSION`.
5. **Архитектурный вопрос:** если нужен чужой API или меняется контракт — остановить задачу,
   выпустить ADR-запрос (контекст, изменение, влияние, миграция), принять решение, обновить
   заголовок/тесты/CHANGELOG, затем продолжить.
6. **Продуктовый вопрос:** если требуется изменить объём/приоритет/обещание пользователю —
   остановиться и задать вопрос product-owner; не решать продуктовые вопросы самостоятельно.
7. **Отчёт о волне:** что сделано, что не сделано, метрики, риски, следующий шаг.

### 7.1 Шаблон задачи агенту-разработчику

```
Роль: Module Owner <module> (зона: <paths>).
Прочитай: docs/PRODUCT_DECISIONS.md; research/CONSTRAINTS.md; include/mt_api/<module>.h (v1.0,
ЗАМОРОЖЕН); research/<отчёт>/report.md §<N>; docs/handoff/<module>.md; docs/perf/<module>.md.
Задача (одна цель): <...>.
Ограничения: не менять include/mt_api/* и чужие src/; бюджет <N> мкс/тик; 0 аллокаций в тике;
детерминизм R1–R15 + M8; флаги mt_deterministic; C17, clang-format.
Приёмка: <тесты>; build/test на доступных целях; contract-check; determinism --replay <r> (для
sim-модулей); замеры в docs/perf.
Не делай: рефакторинг чужого, новые зависимости без ADR, ручные бинарники, правки research/.
Верни: список файлов, вывод тестов и замеров, отклонения/открытые вопросы, следующий шаг.
```

### 7.2 Волны интеграции

- **Волна 1 (Stage 0–1):** Build/QA, Math & Physics, Powertrain, App/Stubs — независимы.
- **Волна 2 (Stage 2–3):** FC SITL, Render, Content Tooling — параллельно с волной 1.
- **Волна 3 (Stage 4–6):** Camera/UI, HID, Integration, QA — сходятся в `mt_app`.
- **Ежедневный smoke:** сборка + реплей 10 с + сравнение хешей. Расхождение хешей блокирует слияние.

---

## 8. Команды и гейты (целевые)

```
mmake build   --preset <p>       # configure + build
mmake test    --preset <p>       # ctest: unit + contract
mmake contract-check             # версии/хеши заголовков, include-граф, символы
mmake determinism --replay <f> --platforms <...>
python scripts/sim_detmath_gate.py
python scripts/check_deps.py
python scripts/check_symbols.py
python scripts/check_flags.py    # по compile_commands.json (там, где есть)
```

Пока `mmake` не реализован, оркестратор использует прямые вызовы CMake/CTest и Python-скрипты из
`scripts/`. Все гейты должны быть запускаемы одной командой из `docs/STATUS.md`.

---

## 9. Спайки: решение и фиксация

| Спайк | Вопрос | Решение по умолчанию | Куда пишем |
|---|---|---|---|
| SPIKE-W1 | Собирается ли Betaflight 4.5.1 SITL под Emscripten без pthread и под clang-cl? | Если нет — **план B2-A:** web с clean-room FC, физика та же; C10 только desktop | `docs/spikes/SPIKE-W1.md` + ADR при провале |
| SPIKE-G1 | Тянет ли GPU класса GT 8600 (2012+) GL 2.1 + FBO бюджет сцены B? | Бюджет C3 сохраняется; стенд 8600 GT не требуется | `docs/spikes/SPIKE-G1.md` |
| SPIKE-W2 | Каковы реальные задержки WebHID/Gamepad/аудио в Chrome? | WebHID (Chromium) → Gamepad → клавиатура; C7 только desktop | `docs/spikes/SPIKE-W2.md` |

Спайк не является продуктовым решением: он даёт факты и предложение, решение фиксирует
оркестратор (или product-owner, если меняется обещание пользователю).

---

## 10. Что оркестратору запрещено

- Менять объём/приоритеты MVP без product-owner.
- Редактировать `research/` (архив) и переписывать историю git.
- Менять `include/mt_api/` без ADR и без инкремента `MT_API_VERSION`.
- Принимать задачи без критериев приёмки и без проверяемых гейтов.
- Добавлять зависимости, редакторы, генерацию ассетов вне CLI-пайплайна.
- Закрывать задачу с красным CI или с непройденным DoD.
- Молча менять лицензию, минимальные системные требования или обещания по web.

---

## 11. Артефакты оркестратора

- `docs/STATUS.md` — доска состояния: этап, волна, задачи (todo/in-progress/review/done), гейты,
  блокеры, следующий шаг.
- `docs/handoff/<module>.md` — состояние модуля после каждой задачи.
- `docs/adr/ADR-NNN-<slug>.md` — решения по контрактам и архитектуре.
- `docs/spikes/SPIKE-*.md` — протоколы спайков.
- `docs/perf/<module>.md` — замеры производительности.
- `docs/PRODUCT_DECISIONS.md` — продуктовая рамка (обновляет только по ответу product-owner).
