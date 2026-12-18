# handoff: camera (T-069)

**Дата:** 2026-12-18. **Задача:** T-069 — camera core по замороженному контракту
`include/mt_api/camera.h`. **Зона:** `src/ui/camera/`, `tests/unit/test_camera*.c`,
`docs/handoff/camera.md` (+ регистрация цели/тестов в `CMakeLists.txt`, покрытие гейтами
`scripts/check_flags.py` и `scripts/check_symbols.py`).

## 1. Что реализовано

- `src/ui/camera/camera.c` — полный контракт `include/mt_api/camera.h`:
  - линза/оптика: `mt_lens_default`, `mt_lens_solve`, `mt_lens_focal_from_hfov`,
    `mt_lens_hfov_from_focal`, `mt_lens_mm_to_ndc`, `mt_lens_ndc_to_mm`,
    `mt_lens_dir_to_ndc`, `mt_lens_ndc_to_dir`, `mt_cam_equiv35_mm`, `mt_cam_fov_string`;
  - камера/вибрация: `mt_cam_build_view`, `mt_cam_vib_init`, `mt_cam_vib_step`,
    `mt_cam_make_view_matrix`;
  - радиолинк/аналог: `mt_link_eval`, `mt_analog_defaults`, `mt_analog_clean`,
    `mt_analog_from_link`, `mt_post_feature_mask`.
- `src/ui/camera/camera_profiles.h/.c` — модульный API профилей камер P1–P5 (и 16:9-вариантов):
  `mt_cam_profile_count`, `mt_cam_profile_get_info`, `mt_cam_profile_fill`,
  `mt_cam_profile_fill_undistorted` (fallback `k1=k2=0`). `include/mt_api/camera.h` не изменялся.
- `tests/unit/test_camera.c` (`camera_unit`, 319 проверок) и
  `tests/unit/test_camera_profiles.c` (`camera_profiles_unit`, 340 проверок).
- CMake-цель `camera` (`mt_add_deterministic_module(camera DEPS core_math ...)`); тесты в
  cleanroom/stub/WASM-сборках; `check_flags.py`/`check_symbols.py` расширены путём
  `src/ui/camera` и библиотекой `camera` (libm/double/FMA-аудит).

Ограничения соблюдены: C17, только `float32`, только `mt_*` из `core_math` (без libm), 0
аллокаций, без глобального мутабельного состояния (таблица профилей — `static const`),
`-Wall -Wextra -Werror`, strict-FP флаги `mt_deterministic`.

## 2. Линза и проекция

- Модели (r = f·g(θ), θ — угол от оптической оси, радианы):
  - `RECTILINEAR`: `r = f·tan θ` (θ clamp < 89°), обратная `atan(r/f)`;
  - `EQUIDISTANT`: `r = f·θ`, обратная `θ = r/f` (FPV-дефолт);
  - `EQUISOLID`: `r = 2f·sin(θ/2)`, обратная `θ = 2·asin(r/(2f))`;
  - `STEREOGRAPHIC`: `r = 2f·tan(θ/2)`, обратная `θ = 2·atan(r/(2f))`.
- `mt_lens_solve`: сенсор `sensor_w/h` → `half_w/h/diag = sqrt(W²+H²)`; `focal_mm` из
  `hfov_deg` (и `zoom`: `eff_hfov = hfov/zoom`, `zoom ∈ [0.25, 8]`); `hfov/vfov/dfov_eff_deg`
  считаются через обратную модель по эффективным полуразмерам. `crop_factor = 43.27 / (2·half_diag)`,
  `equiv35_mm = focal_mm · crop_factor`.
- Диапазон HFOV: вне `120..160°` — `MT_ERR_CONFIG`, значение клампится, дескриптор остаётся
  валидным (`valid=1`), текст ошибки в `err`; `NULL` — `MT_ERR_INVALID`. Битый `aspect_mode`,
  `zoom`, сенсор/нечисловые поля санитизируются с `MT_ERR_CONFIG`.
- **DFOV-разворот** (`report.md` §4): если угол угла кадра `θ_corner > π/2` (эквивалентно
  HFOV > 144° для 4:3 equidistant), `dfov_eff = 360° − 2·θ_corner`: 145° → 178.75°,
  150° → 172.5°, 160° → 160.0°.
- **Errata:** таблица `research/06_camera_ui/camera_shaders.md` §1.2 (VFOV 103.9°/DFOV 143.3°
  для 2.1 мм) устаревшая; реализованы формулы `report.md` §4: f=2.09939 мм → 131.0°/98.25°/163.75°.
- Аспекты (NDC-масштабы `ndc_per_mm`):
  - `STRETCH`: `(1/half_w, 1/half_h)`;
  - `LETTERBOX`: `(0.75/half_w, 1/half_h)`, видимая область `|ndc_x| ≤ 0.75`;
  - `CROP`: `(1/half_w, 1/half_crop_h)`, `half_crop_h = half_w·9/16` (clamp к `half_h`);
    `vfov_eff`/`dfov_eff` считаются по кроп-области (эквивалентно 16:9-кадру).
  `mt_lens_ndc_to_mm`/`mt_lens_ndc_to_dir` возвращают 0 вне видимого растра (`LETTERBOX`-поля,
  16:9-кроп); `mt_lens_mm_to_ndc` — линейное отображение без клампа.
- Brown-Conrady (как в шейдере `mt_project`): `n = s/half_diag`, `r² = n·n`,
  `rad = 1 + k1·r² + k2·r⁴`, `tang = (2p1·nx·ny + p2(r²+2nx²), p1(r²+2ny²) + 2p2·nx·ny)`,
  `n' = n·rad + tang`, `ndc = n'·half_diag·(ndc_per_mm_x, ndc_per_mm_y)`.
  Обратная `mt_lens_ndc_to_dir`: Ньютон для `n' → n` (≤8 итераций, аналитический Якобиан),
  затем обратная модель проекции в направление камеры (`+Z` вперёд). Round-trip `dir↔ndc`
  проверен на 0°/30°/60° (и диагонали 30°) для всех 7 профилей: ошибка ≤1e-4.
- `mt_lens_default`: equidistant, 131°, 1/3" 4.8×3.6, zoom 1, `k1=-0.015, k2=0.004, p1=p2=0`,
  STRETCH; f=2.09939, VFOV 98.25°, DFOV 163.75°, crop 7.2117, equiv35 15.14.
- `mt_cam_fov_string`: EN `"131° H / 98° V"`, RU `"131° гор. / 98° верт."` (UTF-8, усечение с NUL).

## 3. Камера/вибрация

- `mt_cam_make_view_matrix`: world→camera GL (-Z вперёд, +Y вверх), column-major;
  `M = mat3_from_quat(q)`, строки view = столбцы `M`, `t = -(row·pos)`.
- `mt_cam_build_view`:
  - поза: `pos + frd_to_world(pose.rot, mount_frd)`; ориентация
    `pose.rot ⊗ (q_pitch(tilt) ⊗ q_base ⊗ q_roll(roll_offset)) ⊗ q_vib`, где
    `q_base = (-0.5,-0.5,0.5,0.5)` переводит GL-базис камеры в FRD; tilt clamp 0..60°;
  - depth: `depth_a = -(far+near)/(far-near) = -1.000125`,
    `depth_b = -2·far·near/(far-near) = -0.100006` (near 0.05, far 800);
  - rolling shutter: `roll_shear = ω_yaw_frd·readout_s·0.5/(hfov_eff/2)`,
    `roll_shift_y = ω_pitch_frd·readout_s·0.5/(vfov_eff/2)`; ноль при
    `MT_CAMF_DISABLE_ROLLSHUT`, `readout_s ≤ 0`, отсутствии угловой скорости;
  - motion vector (локальные оси камеры): `motion_x = w_cam.y·shutter/(hfov/2)`,
    `motion_y = -w_cam.x·shutter/(vfov/2)`;
  - `exposure_frac = clamp(shutter_s·fps, 0, 1)`; `f_px = (width/2)/tan(hfov_eff/2)`,
    `cx=width/2`, `cy=height/2`; `flags = rig->flags`;
  - вибрация: при `DISABLE_VIBRATION`/`RESET_VIBRATION`/`vib==NULL` игнорируется; иначе
    угловой джиттер `amp·vib_gain·0.0025·sin/cos(2·avg(phase))` вокруг локальных X/Y и сдвиг
    позиции `(sway_x, sway_y)·vib_gain` в мировых осях камеры.
- `mt_cam_vib_step` (детерминированная модель, фиксированный порядок):
  - фазы роторов: `phase[i] += 2π·(rpm/60)·blades·dt`, wrap `[0, 2π)`;
  - цель амплитуды: `0.25·Σ clamp(rpm/30000,0,2)² · clamp(motor_cmd,0,1)` при `armed`, иначе 0;
    сглаживание `1-exp(-dt/τ)`, `τ = 0.08 c` (атака) / `0.20 c` (спад);
  - `contact_flags`: каждый установленный бит даёт импульс velocity (±0.9/±0.7), clamp ±3;
  - подвес: пружина-демпфер `k = 7737.87`, `c = 21.11` (14 Гц, ζ=0.12), semi-implicit Euler с
    подшагами ≤0.02 c (≤8), `sway ∈ [-0.10, 0.10]`.

## 4. Радиолинк и аналог

- `mt_link_eval` (Friis/Fresnel/поляризация/multipath, `analog_link.md` §2):
  - `d_eff = max(dist, 0.001 м)/range_scale`; `FSPL = 32.44 + 20log10(d_km) + 20log10(f_MHz)`;
  - `N = −174 + 10log10(B_Hz) + NF`; при 8 МГц/NF 4: −100.969 дБм; FSPL(1 км, 5800) = 107.709 дБ;
  - golden (G=2/2, cable 0.5, range_scale=1, multipath 0): 500 мВт — Pr 100 м −57.209 дБм
    (SNR 43.76), 1 км −77.209 (SNR 23.76); 25 мВт 100 м −70.209 (SNR 30.76); `range_scale=0.35`
    1 км → SNR ≈14.64 дБ;
  - окклюзия: 1 центральный луч + `fresnel_samples` (0/1/4, clamp) лучей через колбэк
    (≤ `1+fresnel_samples` вызовов); лучи смещены на `0.6·F1` по перпендикулярному базису;
    `fresnel_clearance = clamp((1−obstruction)·avg(1−occ_i), 0, 1)` (при 0 лучей — `1−obstruction`);
  - ножевая дифракция ITU-R P.526: `F1 = 17.32·sqrt(d_km/(4·f_GHz))`, `c = 0.6·clearance`,
    `v = −√2·c`, `L_F = max(0, 6.9 + 20log10(sqrt((v−0.1)²+1)+v−0.1))`; c=0 → 6.03 дБ, c=0.6 → 0;
    `L_obstr_total = 28·obstruction^1.3 + L_F`;
  - поляризация: оси `+Z` локальных систем `drone_rot`/`pilot_rot`, `pol_cos=|dot|`,
    `L_pol = −20log10(max(pol_cos,0.05))`; при `pol_cos < 0.7071` добавляется
    `pol_loss_linear_db` и флаг `MT_LINKF_POL_MISMATCH`;
  - multipath: `h_tx=max(drone_pos.y,0)`, `h_rx=max(home_pos.y,0)`,
    `Δd = 2·h_tx·h_rx/d_eff`, `λ = 299.792458/f_MHz`, `φ = 2πΔd/λ + 2·sim_time_s`,
    `fade = −gain·9·(0.5−0.5cosφ)`, `ghost = gain·(0.5+0.5cosφ)`; флаг при `fade < −3` или `ghost > 0.15`;
  - флаги: `LOS` (`obstruction ≤ 0.001`), `FRESNEL_BLOCKED` (`clearance < 0.999`),
    `POL_MISMATCH`, `MULTIPATH`, `OVER_RANGE` (`snr < snr_usable_db`),
    `NO_ANTENNA` (`tx_gain ≤ 0 && rx_gain ≤ 0`). Битые `freq/bandwidth/range_scale` → clamp +
    `MT_ERR_CONFIG`; `NULL` → `MT_ERR_INVALID`.
- `mt_analog_defaults`: 30/15/22/18/26 дБ (noise/snow/sync/freeze/chroma), AGC 0.25/1.20 с,
  max_freeze 0.30 с. `mt_analog_clean`: всё 0, `saturation=1`, `agc_gain=1`, `flags=0`.
- `mt_analog_from_link`: пороги по `analog_link.md` §3 (`noise`, `chroma_bleed`, `saturation`,
  `ringing`, `sync_jitter`, `tear=0.03·j²`, `roll=40·j²`, `freeze_strength`, `snow`,
  `vignette=0.35+0.25·snow`); ghost/ghost_offset_px выводятся из `fade_db`/флага `MULTIPATH`
  (приближение, т.к. в `mt_video_link` нет фазы/echo-полей); `chroma_shift_px=0.8`, `dirt=0.2`,
  `interlace=clamp(0.25+0.5·sync_jitter,0,1)` — не от SNR.
  - AGC: target `clamp(1+0.4·snow, 0.70, 1.40)`, `g += (target−g)·(1−exp(−dt/τ))`,
    `τ = attack/release`; `agc_state` инициализируется 1.0 при невалидном/вне диапазона.
  - Freeze: `freeze_state` — накопленное время удержания; при `snr < freeze_start_db` и
    `fs < max_freeze_s·freeze_strength` кадр заморожен и `fs += dt`; по достижении hold —
    удержание прекращается; при восстановлении SNR `fs=0`. `fs ≤ max_freeze_s`.
  - `noise_seed`: детерминированный avalanche-хеш битов (snr, distance, fade, agc, freeze, dt,
    flags) → `[0,1)`.
  - `flags`: `AGC|VIGNETTE|CA|DIRT` всегда; `NOISE/SNOW/CHROMA/RINGING/GHOST/SYNC/FREEZE` — по
    ненулевому параметру/активной заморозке; `INTERLACE` при `interlace>0`.
- `mt_post_feature_mask`: LOW = `NOISE|SNOW|VIGNETTE|SCANLINES`; MEDIUM = LOW +
  `CHROMA|RINGING|GHOST|AGC|INTERLACE|SYNC`; HIGH = MEDIUM + `CA|DIRT|MOTION_BLUR|ROLLING_SHUT|FREEZE`;
  неизвестный профиль → LOW.

## 5. Профили камер (решения PO по OQ T-067)

- **OQ-A (гибрид):** P3 RunCam Phoenix 2 SP V3 — реальные размеры сенсора 1/2.8" `5.37×4.04 мм`
  (H/V опубликованы раздельно); P1/P2/P4/P5 — эталон 1/3" `4.8×3.6 мм`. Реальный формат/размеры
  сенсора и паспортные f/FOV — в метаданных (`mt_cam_profile_info`).
- **OQ-B:** `focal_mm` всегда выводится `mt_lens_solve` из `hfov_deg` и `sensor_w_mm`;
  паспортное f (`focal_mm_phys`) — только метаданные.
- Все: `model=MT_LENS_EQUIDISTANT`, `p1=p2=0`, `zoom=1`; `k1/k2` — оценки T-067 с явным
  `k_source`; fallback `mt_cam_profile_fill_undistorted()` (k1=k2=0).

| ID | Профиль (id_str) | Сенсор для solve | HFOV | k1 / k2 | Аспект | f, мм | VFOV | DFOV | k_source |
|---|---|---|---|---|---|---|---|---|---|
| P1 | Caddx Ratel 2 (`caddx_ratel2`) | 4.8×3.6 (реал. 1/1.8" 7.18×5.32) | 131.0 | −0.015 / 0.004 | 4:3 STRETCH | 2.0994 | 98.25 | 163.75 | camera.h default |
| P2 | Foxeer Micro Predator 5 M8 (`foxeer_predator5_m8`) | 4.8×3.6 (1/3") | 125.0 | −0.12 / 0.04 | 4:3 STRETCH | 2.2002 | 93.75 | 156.25 | estimate: fisheye/wide M8 |
| P3 | RunCam Phoenix 2 SP V3 (`runcam_phoenix2_sp_v3`) | **5.37×4.04** (1/2.8") | 122.0 | −0.04 / 0.01 | 4:3 STRETCH | 2.5220 | 91.78 | 152.67 | estimate: low-distortion |
| P3 16:9 | Phoenix 2 SP V3 16:9 (`..._169`) | **5.37×4.04** | 122.0 | −0.04 / 0.01 | 16:9 CROP | 2.5220 | 68.63 | 139.98 | estimate: low-distortion |
| P4 | Foxeer Toothless 2 wide (`foxeer_toothless2_wide`) | 4.8×3.6 (реал. 1/2" 6.4×4.8) | 145.0 | −0.16 / 0.05 | 4:3 STRETCH | 1.8967 | 108.75 | 178.75 (разворот) | estimate: wide 1.7mm |
| P4 16:9 | Toothless 2 16:9 (`..._169`) | 4.8×3.6 | 145.0 | −0.16 / 0.05 | 16:9 CROP | 1.8967 | 81.56 | 166.37 | estimate: wide 1.7mm |
| P5 | Caddx Ant (`caddx_ant`) | 4.8×3.6 (1/3") | 150.0 | −0.20 / 0.07 | 4:3 STRETCH | 1.8335 | 112.5 | 172.5 (разворот) | estimate: fisheye/wide |

- Паспортные данные в метаданных: P1 D165, f 2.1 (1/1.8", 1200TVL, M12); P2 H125/D155, f 1.7
  (1/3", 1000TVL, M8); P3 4:3 D155/H122/V92 и 16:9 D138/H122/V68, f 2.1 (1/2.8", 1500TVL, M8);
  P4 4:3 WIDE H145/D180, 16:9 H145/D165, f 1.7 (1/2", 1200TVL, M12); P5 D165, f 1.8 (1/3",
  1200TVL, M8); `source_url` — из `profiles.json`.
- 16:9-профили сделаны только для P3 и P4 (где производитель публикует 16:9 FOV); для
  P1/P2/P5 данных 16:9 нет — профиль один (4:3 STRETCH), не выдумывался.
- Сверка с паспортом: P3 4:3 VFOV 91.78 при паспорте 92; P3 16:9 VFOV 68.63 при 68;
  P4 16:9 DFOV 166.37 при 165; P4 4:3 DFOV-разворот 178.75 при паспорте 180 (график >180
  для HFOV>144 не определён, см. `report.md` §4).

## 6. Тесты и гейты

- `camera_unit` (319 проверок): golden линзы/4 моделей, `mt_lens_solve` clamp/`MT_ERR_CONFIG`,
  DFOV-разворот 145/150/160, STRETCH/LETTERBOX/CROP mm↔ndc, round-trip dir↔ndc (0/30/60° +
  диагональ), fov_string EN/RU/усечение, view matrix, build_view (tilt/mount/depth/rollshut/
  motion/exposure/f_px/вибрация/флаги), vibration (детерминизм, фазы, затухание, импульсы),
  link (golden Pr/N/SNR, range_scale, окклюзия/Fresnel c=0→6.03 дБ, поляризация, multipath,
  флаги), analog (пороги 40/30/26/22/18/15/4/0 дБ, монотонность, AGC attack/release, freeze
  hold, `noise_seed`, детерминизм ×2, clean/defaults), post mask.
- `camera_profiles_unit` (340 проверок): метаданные (OQ-A/OQ-B, k_source, source_url),
  golden всех 7 профилей (f/H/V/D/crop/equiv35/k), fallback k=0, round-trip 0/30/60° и
  диагонали для всех профилей (с дисторсией и без), P3-гибрид 5.37 мм, DFOV-разворот.
- `ctest -LE slow -j4`: **40/40 PASS**, 43,0 с (Windows GCC 16.2.0, Release).
- Stub (`-DMT_FC_BACKEND=stub`): сборка `camera` и оба camera-теста PASS.
- `check_deps.py`: OK (14 модулей, граф ацикличен; camera deps — только `core_math`).
- `check_flags.py --compile-commands`: OK (27 детерминированных файлов, gcc; включены
  `src/ui/camera/*.c`).
- `check_symbols.py --build-dir ... --platform windows`: OK (8 библиотек, 55 055 инструкций;
  `camera` — 4 835 инструкций, 0 нарушений libm/double/FMA).
- WASM локально не прогонялся (в среде Emscripten 3.1.40, целевой 7.0.5 — CI); цели
  `test_camera`/`test_camera_profiles` добавлены в список Node-link-опций CMake.

## 7. Перф (локальный замер, GCC 16.2.0 -O2, 200k итераций, тёплый кэш)

- `mt_lens_solve` ≈ 0,02 мкс; `mt_cam_build_view` ≈ 0,37 мкс; `mt_link_eval` (без occ) ≈ 0,15 мкс;
  `mt_analog_from_link` ≈ 0,05 мкс. Все функции O(1), 0 аллокаций, без I/O; отдельного
  perf-бюджета не требуют (вызываются раз на кадр; профиль камеры зависит только от констант).

## 8. Отклонения / ограничения / открытые вопросы

1. **`noise_seed` и отсутствие frame_counter:** в замороженной сигнатуре
   `mt_analog_from_link()` нет номера кадра; сид — детерминированный хеш входов/состояния
   (snr, distance, fade, agc, freeze, dt, flags). В статичном кадре он стабилен; для
   гарантированно разного зерна между кадрами рендерер должен смешивать свой счётчик кадра
   (`u_frame`) или менять `agc_state`/`freeze_state` на границе кадра. Если PO/оркестратор
   захочет строгий per-frame counter — потребуется append-only поле/параметр в `camera.h`
   (ADR, вне T-069).
2. **Паспортные DFOV 16:9:** P3 16:9 расчётный DFOV 139.98° при паспорте 138°; P4 16:9 166.37°
   при 165° (следствие `equidistant` на 4:3-геометрии и `CROP`=`half_w·9/16`). HFOV/VFOV
   совпадают в пределах 0.6°. P3 4:3 DFOV 152.67° при паспорте 155° (расхождение отмечено в
   `report.md` §3.1).
3. **k1/k2 — оценки** (паспортов нет), `k_source` обязателен; fallback `k1=k2=0`
   (`mt_cam_profile_fill_undistorted`). P1/P5 `hfov_deg` — расчётные/оценочные (см. T-067).
4. **Аппроксимации link/analog:** поляризационная доплата `pol_loss_linear_db` применяется при
   `pol_cos < 0.7071` (в контракте нет типа антенны); `MT_LINKF_NO_ANTENNA` — оба усиления ≤0;
   `fresnel_clearance` при `fresnel_samples=0` выводится из `1−obstruction`; multipath берёт
   высоты как `max(y,0)` (Y-up мир) и фазу `2·sim_time_s`; в `mt_analog_params` ghost/offset
   выводятся из `fade_db` (в `mt_video_link` нет echo-поля); `chroma_shift_px`/`dirt` —
   константы аналогового вида (не от SNR), `interlace` — от `sync_jitter`.
5. **Freeze:** `freeze_state` трактуется как накопленное время удержания (сброс при
   восстановлении SNR); при повторном падении SNR после истечения hold без восстановления
   удержание не перезапускается (иначе бесконечная заморозка). Семантика зафиксирована тестом;
   при необходимости «цикличной» заморозки — уточнить у PO/оркестратора.
6. **Вибрация:** `contact_flags` трактуется как импульс на каждый вызов с ненулевыми битами
   (вызывающий должен передавать событие/фронт или короткий импульс); `MT_CAMF_RESET_VIBRATION`
   в `mt_cam_build_view` трактуется как «игнорировать vib этот кадр» (сам сброс делает
   вызывающий через `mt_cam_vib_init`). `mt_cam_vib_step` не зависит от флагов `rig` (их нет
   в `mt_cam_vib_in`).
7. **OQ-1 (позиция пилота → SNR):** решён PO (2026-12-18) для Stage 4 — «дом пилота» = точка
   спавна уровня/старта; реализация — T-082 (`src/app/video_link.c/.h`), см. раздел T-082 ниже.
   `mt_link_eval` по-прежнему получает `home_pos`/`pilot_rot` явно.
8. **OQ-3 / UI:** профили — модульный API (`camera_profiles.h`), публичный `camera.h` не
   изменялся; интеграция в UI/гараж — T-074 после утверждения концепции PO.
9. **WASM:** локальный Emscripten 3.1.40 не целевой (7.0.5); полный WASM-прогон — в CI.


## 9. T-082 — радиотракт/VTX Stage 4 (`src/app/video_link.c/.h`)

**Дата:** 2026-12-18. **Зона:** `src/app/video_link.c/.h`, `src/app/mt_preset.c/.h`,
`presets/drone_*.json`, `tests/unit/test_video_link.c`, `CMakeLists.txt`,
`scripts/check_flags.py`, `scripts/check_symbols.py`, `docs/handoff/camera.md`.
`include/mt_api/*`, `research/`, `tools/mt_test_frames.c`, `src/render/`, `shaders/` не изменялись.

### 9.1 Модуль и API

- CMake-цель `video_link` (`mt_add_deterministic_module(video_link DEPS core_math camera
  render_retro)`); только float32, `mt_*` из `core_math`, без libm/аллокаций/wall-clock;
  включена в `check_flags.py` (`src/app/video_link.c`) и `check_symbols.py` (`video_link`).
- `mt_vl_config { mt_link_desc link; mt_analog_tuning tuning; uint32_t feature_mask; }`:
  - `mt_vl_config_default()` — дефолты 5" класса: 5800 МГц, 27 дБм (500 мВт), 2/2 dBi,
    cable 0.5 дБ, NF 4 дБ, полоса 8 МГц, `snr_usable_db` 6 дБ, `pol_loss_linear_db` 3 дБ,
    `multipath_gain` 0.35, `range_scale` 0.35, `fresnel_samples` 4, `tuning` из
    `mt_analog_defaults()`, `feature_mask=0` (все флаги).
  - `mt_vl_config_apply_preset(&cfg, &preset_vl)` копирует VTX/антенны из пресета.
- `mt_vl_home { pos, rot, kind, source }` — дом пилота (OQ-1: точка спавна):
  - `mt_vl_home_from_mtlvl(bytes, size, prefer_kind, &home)` — читает SPWN-секцию `.mtlvl`
    (elem 64 Б: kind +4, pos f32x3 +8, rot f32x4 +20), без аллокаций; `prefer_kind`:
    `MT_VL_SPAWN_ANY` (freestyle → respawn → любой), `MT_VL_SPAWN_FREESTYLE`,
    `MT_VL_SPAWN_RESPAWN`, `MT_VL_SPAWN_RACE`. Кватернион `transform.rotation` уровня —
    ориентация GL-локальной системы (-Z вперёд, +Y вверх); переводится в FRD->world
    `q_world = q_spawn ⊗ q_canon` (`q_canon=(0.5,0.5,−0.5,0.5)`), чтобы ось антенны (+Z FRD,
    вниз) оставалась вертикальной при любом yaw спавна. Нулевой `q_spawn` = identity.
    Полноту/хеш файла helper не проверяет (ожидается уже проверенный `.mtlvl`/`rr_level_load`).
  - `mt_vl_home_from_cp_desc(&cp_desc, &home)` — `spawn_pos/spawn_rot` (`spawn_rot` FRD->world;
    нулевой = канон `(0.5,0.5,−0.5,0.5)`); `MT_ERR_CONFIG` при нечисловых полях.
  - `mt_vl_home_set_pose(&home, pos, rot_or_NULL)` / `mt_vl_home_default()`.
- `mt_vl_state { agc_state=1.0, freeze_state=0.0, frame_index=0, reserved }` — caller-owned,
  переживает кадры; `mt_vl_state_init()` при старте уровня/реплея/смене пресета.
- `mt_vl_eval_link(&link, &cfg, &home, &drone_pose, level_or_NULL, sim_time_s, &ray_calls)` —
  только `mt_link_eval`: Friis/Fresnel/поляризация/multipath; `level!=NULL` передаёт
  occlusion-callback, вызывающий `rr_level_raycast` по COLL (центральный луч + `fresnel_samples`
  лучей, ≤ `1+fresnel_samples` вызовов). Callback: 0/1 (луч не пересёк коллайдер / пересёк);
  отрезок укорачивается на 0.02 м с каждого конца (защита от самопересечения у поверхности).
- `mt_vl_update(&state, &cfg, &home, &cp_state, level_or_NULL, sim_time_s, dt_s, &frame)`:
  1. санитизация конечности/диапазонов config/home/pose/time/dt (при исправлении — `MT_ERR_CONFIG`,
     но `frame` всегда конечен и заполнен; `NULL` в обязательных входах — `MT_ERR_INVALID`);
  2. `mt_link_eval` → `frame.link` (диагностика: `snr_db`, `rx_power_dbm`, `noise_dbm`,
     `distance_m`, `obstruction`, `fresnel_clearance`, `pol_cos`, `pol_loss_db`, `fade_db`,
     `flags` `MT_LINKF_*`);
  3. `mt_analog_from_link(&frame.analog, &frame.link, &cfg.tuning, dt, &state.agc_state,
     &state.freeze_state)` — AGC/freeze сохраняются между кадрами;
  4. `noise_seed` дополнительно смешивается avalanche-хешем с `state.frame_index` (номер кадра
     инкрементируется на каждый посчитанный кадр; wall-clock нет);
  5. `frame.analog.flags &= cfg.feature_mask`, если `feature_mask != 0`; `frame.ray_calls` —
     фактическое число лучей, `frame.frame_index`, `frame.dt_s`.
- Крайние случаи: `distance=0` → `d_eff=0.001 м`, конечный максимальный SNR (~128 дБ при 500 мВт);
  перекрытие → `obstruction`/Френель режут SNR (полное перекрытие +28 дБ + ножевой дифракцией);
  `range_scale` укорачивает звено; нечисловые входы санитизируются; `vel`/`ang_vel` позы в
  радиомодели не участвуют (в `mt_link_eval` нет Доплера; ориентация уже в `rot`).

### 9.2 VTX/антенны из пресета

- В `presets/drone_*.json` добавлен опциональный корневой объект `"video_link"` (12 полей:
  `freq_mhz`, `tx_power_dbm`, `tx_gain_dbi`, `rx_gain_dbi`, `cable_loss_db`,
  `rx_noise_figure_db`, `rx_bandwidth_mhz`, `snr_usable_db`, `pol_loss_linear_db`,
  `multipath_gain`, `range_scale`, `fresnel_samples`); в `notes` зафиксировано происхождение.
- Значения — **оценки класса** (не стенд, research не редактировался):

  | Пресет | VTX | Антенна/кабель (TX/RX) | Остальное |
  |---|---|---|---|
  | `drone_3_cinewhoop` | 200 мВт / 23 дБм | RHCP 2 dBi / 0.5 дБ | 5800 МГц, 8 МГц, NF 4 дБ, usable 6 дБ, pol 3 дБ, multipath 0.35, range 0.35, fresnel 4 |
  | `drone_5_freestyle` | 500 мВт / 27 дБм | RHCP 2 dBi / 0.5 дБ | то же |
  | `drone_7_longrange` | 1000 мВт / 30 дБм | RHCP 2 dBi / 0.5 дБ | то же |

- `mt_preset.h/.c`: `mt_preset_video_link`, `mt_preset_video_link_default()`,
  `mt_preset_load_video_link_text/file()`. Старые `mt_preset_load_text/file` / формат v2 /
  `test_presets` не сломаны: ключ `"video_link"` добавлен в `ROOT_KEYS` и валидируется при
  наличии; без него пресет грузится как раньше, а отдельный загрузчик возвращает дефолты 5".
  Диапазоны валидации пресета: freq 5000–6000 МГц, tx_power −10…40 дБм, gains 0…12 dBi,
  cable 0…10 дБ, NF 0…15 дБ, BW 1…40 МГц, usable 0…30 дБ, pol 0…12 дБ, multipath 0…1,
  range 0.05…2, fresnel 0…4. Схема в `research/06_camera_ui/drone_preset.schema.json`
  (ui_layer v1, другой формат) не менялась.

### 9.3 Подключение в T-075/T-076 (mt_app)

```c
/* init (после чтения/валидации .mtlvl и пресета): */
mt_vl_home home;
mt_vl_home_from_mtlvl(mtlvl_bytes, mtlvl_size, MT_VL_SPAWN_ANY, &home); /* или from_cp_desc */
mt_preset_video_link pvl;
mt_preset_load_video_link_file(preset_path, &pvl, err, sizeof err);
mt_vl_config cfg;
mt_vl_config_default(&cfg);
mt_vl_config_apply_preset(&cfg, &pvl);
cfg.feature_mask = mt_post_feature_mask(MT_POST_MEDIUM); /* по выбранному профилю */
mt_vl_state vl_state;
mt_vl_state_init(&vl_state);
mt_vl_frame vl_frame;

/* каждый рендер-кадр (после T-081 рендер 3-проходный; cp_state — свежий снапшот): */
mt_vl_update(&vl_state, &cfg, &home, &cp_state, level, sim_time_s, dt_s, &vl_frame);
rr_frame_desc fd = ...;
fd.analog = &vl_frame.analog;   /* Pass 2 VTX; NO_POST игнорирует */
```

- Смена уровня/пресета → пересчитать `home`/`cfg` и вызвать `mt_vl_state_init()`.
- `mt_vl_update` вызывается на рендер-частоте (не в тике 8 кГц), читает только `const cp_state`
  и `const rr_level_gpu`; физика/`fc_state_hash`/golden не затрагиваются.
- `tools/mt_test_frames.c` не изменялся (SNR там по-прежнему задаётся флагом `--snr`).

### 9.4 Точность/упрощения и тесты

- Окклюзия бинарная (0/1) по каждому лучу (raycast возвращает первое попадание); коллайдеры
  обходятся линейно (43 в `race_ring`), ≤5 лучей на кадр; оценка по `rr_level_raycast` —
  0.6–3 мкс на луч (≈3–15 мкс/кадр), плюс `mt_link_eval` ~0.15 мкс и `mt_analog_from_link`
  ~0.05 мкс; бюджет кадра не затронут.
- `fade`/ghost — из двухлучевой модели `mt_link_eval` (как в T-069); Доплер/скорость не
  моделируются; `vel`/`ang_vel` не влияют на SNR.
- Санитизация: нечисловые/внедиапазонные config/home/pose/time/dt (dt clamp 0…10 с) дают
  `MT_ERR_CONFIG` с конечным результатом; quaternion нормализуется; нулевой home/pose rot =
  канон FRD->world.
- `test_video_link.c` (`video_link_unit`, 229 проверок): пресеты (3"/5"/7", legacy без
  `video_link`, негативные кейсы), дом из `.mtlvl` race_ring/bando и `cp_desc`, FSPL
  (100→200→400 м +6.02 дБ), `range_scale` 0.35 (~9.12 дБ), мощность VTX 25/500/1000 мВт и
  пресеты (+4/+3 дБ), поляризация 90° (~29 дБ, флаг), multipath/fade и ghost, окклюзия
  реального `race_ring.mtlvl` (склад: obstruction≈1, −SNR ≥30 дБ, 5 лучей; чистая точка),
  analog на высоком/среднем/низком/очень низком SNR, `feature_mask`, AGC attack/release,
  freeze/hold/сброс, детерминизм ×2 (60 кадров), `noise_seed` по номеру кадра, валидация
  NaN/отрицательный dt/NULL, неизменность `cp_state` и `cp_state_hash`.
