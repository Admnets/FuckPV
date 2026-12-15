# handoff: fc_sitl (Stage 0 stub)

**Состояние:** `src/stubs/fc_stub.c` — детерминированная заглушка `fc_sitl.h` ABI v2.
Все моторы — 0, OSD пустой (30×16), MSP/Blackbox пустые, `fc_version_string()` = "fc_sitl 2.0 stub (Stage 0)".

**Проверено:** компиляция заголовков, `headers_compile`, `check_symbols` PASS; в `mt_sim` не
используется для физики free_fall (вход нулевой).

**Ограничения:** нет Betaflight, нет IMU-модели, нет MSP/CLI/Blackbox/OSD; `fc_state_hash` —
простая FNV-подобная свёртка счётчика OSD.

**Следующий шаг:** Stage 2 / SPIKE-W1 (Dev-C): submodule Betaflight 4.5.1 + патч-сет 0001–0008,
host-HAL, vSPI-чипы ICM-42688P/BMI270/MAX7456/W25Q128, MSP/CLI, Blackbox. При провале SPIKE-W1 —
clean-room FC для web за тем же заголовком (план B2-A).
