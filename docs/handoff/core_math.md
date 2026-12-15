# handoff: core_math (Stage 0)

**Состояние:** реализован в `src/core/math/core_math.c` + `mt_xxh64.c/.h`, проходит golden-гейт.

- `det_math_gate`: 13/13 хешей совпали (sin, cos, tan, exp, log, log2, rsqrt, floorf, ceilf,
  roundf, rintf, atan2, pow) на GCC 16.2.0 `-O2 -ffp-contract=off -fno-fast-math`.
- Реализованы vec3, quat, mat3, RNG (SplitMix64 + xoshiro256**), FRD↔world, wrap/euler rates.
- `mt_fp_env_init/ok`: x86 GCC/Clang — через MXCSR asm; MSVC — `_controlfp_s`; ARM/WASM — no-op/1
  (требует проверки FPCR на ARM в CI).
- `mt_exp2` реализован как `mt_exp(x*LN2)` — не проверен golden-векторами (в наборе отсутствует).
- `mt_rsqrt` помечен «не для физики» (ошибка ~1.7e-3).
- Известные ограничения: `mt_euler_rates_frd` — приближение для OSD/телеметрии (не для интеграции).

**Следующий шаг:** подтвердить хеши на linux-gcc 13, ARM64 (QEMU), emcc 7.0.5; добавить тесты
vec/quat/RNG; проверить отсутствие FMA/double в бинарнике на всех платформах.
