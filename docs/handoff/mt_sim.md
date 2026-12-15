# handoff: mt_sim / .mtreplay (Stage 1)

**Состояние:**
- `src/app/mt_replay.c/.h` — `.mtreplay` v2 writer/reader (заголовок 96 Б, сэмплы 48 Б Q15,
  hash-манифест, трейлер 16 Б, CRC-32C заголовка/файла, чтение v1); формат не изменялся.
- `src/app/mt_sim_main.c` — CLI `--headless --replay <f> [--ticks N] [--hash-every K] [--out file]
  [--platform LABEL] [--scenario {free_fall,hover,step,terminal,crash}] [--allow-nan]`,
  `--gen-replay <f>`; сценарные детерминированные входы (замкнутый контроллер высоты для `hover`,
  ступенька `step`, свободное падение с drag `terminal`, удар о землю `crash`).
- `src/app/mt_default_desc.c/.h` — дефолтный валидный `cp_desc` (пресет 5" freestyle) до появления
  JSON-загрузчика. Пресеты `presets/drone_{3_cinewhoop,5_freestyle,7_longrange}.json` созданы,
  валидность полей проверена временным harness (loader — следующий шаг).
- Эталонные реплеи `tests/replays/{free_fall,hover,step,terminal,crash}.mtreplay` и golden
  `tests/determinism/golden/{...}.hashes`; `free_fall` перегенерирован под канонический
  `cp_state_hash` (ADR-020), final `0x467187F2A9315499`.

**Проверено:** `test_replay` PASS; 5 ctest-determinism (`determinism_free_fall`, `det_hover`, `det_step`,
`det_terminal`, `det_crash`) PASS на Windows GCC 16.2.0 и WASM Emscripten 7.0.5 (Node 24.19.0);
`scripts/run_determinism.py --scenario` (default free_fall).

**Ограничения:** сценарий не хранится в заголовке `.mtreplay` v2 (формат заморожен) — при `--replay`
передаётся через CLI/`run_determinism.py`; `hover/step/crash` используют скриптовый вход, а не FC
(реальный ZOH-вход FC — Stage 2). `config_hash` free_fall = 0.

**Следующий шаг:** Stage 2 — подключить `fc_sitl` (Betaflight/clean-room) к `mt_sim`, hover-реплей
60 с с реальным ZOH, загрузчик пресетов, golden на `linux-gcc 13.x` (CI).
