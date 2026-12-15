# handoff: mt_sim / .mtreplay (Stage 0)

**Состояние:**
- `src/app/mt_replay.c/.h` — `.mtreplay` v2 writer/reader: заголовок 96 Б, сэмплы 48 Б (Q15),
  hash-манифест, трейлер 16 Б; CRC-32C заголовка и файла, magic `"MTRL"`; чтение v1 (64 Б, без CRC).
- `src/app/mt_sim_main.c` — CLI `--headless --replay <f> [--ticks N] [--hash-every K] [--out file]
  [--platform LABEL] [--scenario NAME] [--allow-nan]`, генерация `--gen-replay <f>`.
- hash-лог `# mt_hashes v2` (совместим с `determinism_qa.md §4`), сравнение с манифестом реплея.
- Закоммичены `tests/replays/free_fall.mtreplay` (8000 тиков, 81 хеш) и
  `tests/determinism/golden/free_fall.hashes`.

**Проверено:** `tests/unit/test_replay.c` (v2 запись/чтение/CRC/манифест/сэмплы, битый CRC
отвергается, чтение v1 с сэмплом) PASS; `determinism_free_fall` PASS; `check_trajectories.py` 12/12 + final.

**Ограничения:** v1 с hash-манифестом не тестировался (только v1 без хвоста); ZOH-маппинг сэмплов
в `mt_sim` реализован, но реальный вход пока не влияет на стаб-физику; `config_hash` free_fall = 0.

**Следующий шаг:** после Stage 1 сгенерировать golden на `linux-gcc 13.x` (AUDIT-001 A-003),
добавить реплеи `hover_10s`, `step_roll_5s`, `crash_fall_10s`, `race_60s`; тест ZOH с реальным
входом в физику/FC.
