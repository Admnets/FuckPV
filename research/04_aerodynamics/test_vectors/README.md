# test_vectors — эталонные значения `core_math` и `core_body`

**Статус: `reference_for_implementation`** — это эталон для реализации, а не «снимок
текущего кода». Если C-реализация расходится с векторами, правится C. Изменение самих
векторов допускается только с повышением `format_version` и записью в changelog
(это эквивалентно изменению численного контракта).

Все числа получены независимой binary32-моделью (`_detmath.py`, numpy 2.5.5,
округление после каждой операции) и **подтверждены второй реализацией на C**
(gcc 16.2.0, `-O2 -ffp-contract=off -fno-fast-math`): см. `../verify/README.md`.

---

## 1. Файлы

| Файл | Что внутри | Размер |
|---|---|---|
| `det_math_vectors.json` | 11 унарных функций: `sin, cos, tan, exp, log, log2, rsqrt, floorf, ceilf, roundf, rintf` + блок `edges` (34 граничных значения × 10 функций) | 1.6 МБ |
| `det_math_atan2.json` | 4096 точек спирали (все квадранты) + 14 особых случаев | 157 КБ |
| `det_math_pow.json` | 1024 пары (база 1e-3…1e3, показатель −3…3) + 17 особых | 40 КБ |
| `trajectories.json` | 5 эталонных траекторий по 8000 тиков, хеши каждые 100 тиков | 6.4 КБ |
| `hashes.json` | манифест всех 20 хешей (13 математических + 5 траекторных + 2 сводных) | 1 КБ |
| `gen_vectors.py` | генератор (перегенерирует все файлы детерминированно) | — |
| `_detmath.py` | эталонная float32-модель математики | — |
| `_test_accuracy.py` | измерение ULP против `double`-эталона (таблица `det_math.md` §9) | — |

## 2. Формат

```json
{
  "$schema": "https://multitool.local/schemas/det_math_vectors.schema.json",
  "format_version": 1,
  "kind": "det_math_vectors",
  "status": "reference_for_implementation",
  "hash_rule": "xxHash64(seed=0) over u32_le(x_bits)||u32_le(y_bits), in listed order",
  "functions": [
    {
      "name": "mt_sin",
      "domain": [-8192.0, 8192.0],
      "count": 4608,
      "hash_xxh64": "0x6B013198BE870521",
      "x_hex": ["0x...", ...],
      "y_hex": ["0x...", ...]
    }
  ]
}
```

- `x_hex`, `y_hex` — **биты** binary32 в hex (не десятичные числа): сравнение всегда
  побитовое, чтобы не зависеть от парсера JSON;
- `hash_xxh64` — хеш по конкатенации `x||y` (для `atan2` — `y||x||r`, для `pow` — `x||y||r`);
- порядок элементов в массивах — часть контракта (векторы не сортируются).

### Сетки

| Функция | Сетка |
|---|---|
| `sin/cos/tan` | 2048 равномерно `[-π, π]` + 2048 лог-магнитуд `10^-38…10^3` (знак чередуется) + 512 равномерно `[-8192, 8192]` = 4608 |
| `exp` | 4096 равномерно `[-87.30, 88.70]` |
| `log/log2/rsqrt` | 4096 лог-равномерно `10^-38…10^38` |
| `floorf/ceilf/roundf/rintf` | 4096 лог-магнитуд `10^-8…10^8` + 4096 из основной сетки |
| `atan2` | 4096 по спирали `(sin t·m, cos t·m)`, `m = 10^(-2+0.25(i mod 23))` |
| `pow` | 1024: база `10^(-3+6(i+0.5)/1024)`, показатель `-3 + 0.1666(i mod 37)` |

Такое покрытие даёт: проверку range reduction на дальних аргументах, поведение у нуля
и денормалей, все квадранты `atan2`, отрицательные основания `pow`, границы домена.

## 3. Как использовать в CI

```bash
# 1) собрать тест (C, без libm)
cc -O2 -std=c17 -ffp-contract=off -fno-fast-math tools/test_det_math.c src/core_math.c -o test_det_math

# 2) прогнать
./test_det_math --vectors test_vectors/ --hashes test_vectors/hashes.json
#    -> "OK 13/13, 0 bit mismatches"
./test_det_math --ulp --max-ulp-table det_math.md   # опционально
```

Тест обязан:
1. сравнить хеши всех 13 случаев;
2. при расхождении — напечатать `имя[индекс] x=0x… got=0x… want=0x…` и ULP-расстояние
   (первые 10 расхождений);
3. вернуть код 1 при любом расхождении.

Матрица CI: `win-x64-msvc`, `linux-x64-gcc`, `linux-x64-clang`, `linux-arm64-gcc`,
`wasm32-emcc` (wasmtime). Один и тот же `hashes.json` для всех.

## 4. Траектории

`trajectories.json` — 5 кейсов, каждый: параметры, сэмплы (hex), хеши каждые 100 тиков,
`final_hash`. Правило хеша — 60-байтная запись:

```
pos.x, pos.y, pos.z, quat.w, quat.x, quat.y, quat.z, vel.x, vel.y, vel.z,
omega.x, omega.y, omega.z   (13 × u32_le)
tick                        (u64_le)
```

Кейсы: `free_fall_dt125us`, `free_fall_dt250us`, `vertical_drag_dt125us`,
`quat_spin_slow` (серия при θ < 1e-3), `quat_spin_fast` (тригонометрическая ветвь).
Они проверяют одновременно `det_math`, порядок операций интегратора и группировку
`mt_quat_mul`.

## 5. Перегенерация

```bash
pip install numpy
python gen_vectors.py        # перезаписывает 5 JSON + hashes.json
python _test_accuracy.py     # печатает таблицу ULP (для det_math.md §9)
```

Генератор детерминирован: повторный запуск даёт те же байты (проверяется в CI:
`git diff --exit-code test_vectors/`).
