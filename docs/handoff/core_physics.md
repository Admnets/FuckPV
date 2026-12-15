# handoff: core_physics (Stage 0 stub)

**Состояние:** `src/stubs/cp_stub.c` — детерминированная заглушка фасада `core_physics`.
Реализует `cp_create/destroy/reset/set_env/get_desc/step/get_state/state_hash/validate`.
Шаг: полунеявный Эйлер `v.y += -9.80665f*dt; p += v*dt` (dt = 1/8000). `cp_state_hash` —
xxHash64 60-байтовой канонической записи позы (`pos`, `quat wxyz`, `vel`, `omega`, `tick` LE).

**Проверено:** `free_fall` финальный хеш `0xA7722B724A049FFC` совпал с `trajectories.json` Agent 04;
`determinism_free_fall` PASS; `check_symbols` PASS.

**Ограничения:** нет реальной физики/аэродинамики/коллизий/моторов; вход `cp_esc_input` игнорируется;
`cp_validate` всегда MT_OK; используется libc `malloc` только в `cp_create`.

**Следующий шаг (Stage 1, Dev-A):** заменить заглушку реальным `core_body` + `core_physics`
(полунеявный Эйлер, экспоненциальная карта кватерниона, аэро, BVH/CCD, коллизии), подключить
`core_powertrain`, 5 эталонных реплеев, бюджеты 0,95–2,27 мкс/тик.
