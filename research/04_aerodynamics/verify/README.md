# verify — независимая C-проверка эталонных векторов

Назначение: доказать, что спецификация `det_math.md` / `physics_model.md` **реализуема
однозначно**, и что эталоны из `../test_vectors/` воспроизводятся побитово на реальном
компиляторе, а не только в Python-модели.

Инструмент: gcc 16.2.0 (MinGW-w64, x86_64-posix-seh), `-O2 -std=c17 -ffp-contract=off
-fno-fast-math`. Те же флаги, что требует `determinism_spec.md` §2.1.

---

## 1. Сборка и запуск

```bash
cd verify
python gen_c_vectors.py          # читает ../test_vectors/*.json -> vectors.h (1.6 МБ)
gcc -O2 -std=c17 -ffp-contract=off -fno-fast-math -o detmath_main.exe detmath_main.c
gcc -O2 -std=c17 -ffp-contract=off -fno-fast-math -o traj_check.exe traj_check.c
./detmath_main.exe
./traj_check.exe
```

`vectors.h` в репозиторий не коммитится (генерируется из JSON) — источник истины JSON.

## 2. Результат (зафиксирован 2026-12-14)

```
sin      n= 4608  bits ok  hash ok  6B013198BE870521
cos      n= 4608  bits ok  hash ok  DAA1795202036633
tan      n= 4608  bits ok  hash ok  555E447BDCA73CF6
exp      n= 4096  bits ok  hash ok  81226D7E82F3748C
log      n= 4096  bits ok  hash ok  6CF636A868BAA7F0
log2     n= 4096  bits ok  hash ok  D38F0F33E69105C1
rsqrt    n= 4096  bits ok  hash ok  5C200F724670AC61
floorf   n= 8192  bits ok  hash ok  85B4A267853F3171
ceilf    n= 8192  bits ok  hash ok  10F6F1C4101A2C4D
roundf   n= 8192  bits ok  hash ok  8D56737CC009B959
rintf    n= 8192  bits ok  hash ok  9136E6737E666938
atan2    n= 4110  bits ok  hash ok  55E46B2C04603C63
pow      n= 1041  bits ok  hash ok  7E0F31FDA548A17E
RESULT: ALL OK

free_fall_dt125us        ok  A7722B724A049FFC
free_fall_dt250us        ok  BA893F477E7CBEAB
vertical_drag_dt125us    ok  3D57563C0866EA46
quat_spin_slow           ok  F2DFE9B103C31DE8
quat_spin_fast           ok  F076FF02B0B3B9B0
RESULT: ALL OK
```

18/18 случаев совпали побитово с первого раза — кроме двух дефектов, найденных и
исправленных в спецификации:

1. **Биты NaN.** `0.0f/0.0f` на x86 даёт `0xFFC00000`, а Python/numpy —
   `0x7FC00000`. Это ломало `mt_pow(-2, 0.5)`. Введено правило M8: NaN только
   константой `MT_NAN = 0x7FC00000` (`det_math.md` §1, `determinism_spec.md` D15).
2. **Порядок `w,x,y,z`** в 60-байтной записи позы: первая версия харнесса писала
   `x,y,z,w` — хеши траекторий не совпали. Порядок зафиксирован
   (`determinism_spec.md` §4.3), харнесс приведён к нему.

Оба случая — ровно те, что дают «необъяснимое» расхождение на одной из платформ
через месяцы после начала разработки, поэтому вынесены в чек-лист CI.

## 3. Ограничения харнесса

- Реализованы только функции, нужные для сверки (нет `mt_exp2`, `mt_truncf`, RNG, vec/quat
  за пределами траекторий). Боевой `core_math` пишется по `det_math.md` целиком.
- Харнесс не проверяет ULP против `double` — это делает `_test_accuracy.py`
  (и обязан делать боевой тест `T-MATH-03`).
- `vectors.h` содержит 1.6 МБ hex-массивов; компиляция ~2 с. Для CI лучше грузить JSON,
  но для одноразовой проверки спецификации этого достаточно.
