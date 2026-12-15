# analog_link.md — аналоговый видеоканал 5.8 ГГц и деградация сигнала

Модуль Agent 06 (камера/видео), контракт `mt_api_camera.h` (`mt_link_*`, `mt_analog_*`).
Цепочка: объектив → сенсор 4:3 → OSD (MAX7456) → композитный PAL → VTX 5.8 ГГц →
эфир → VRX → экран. Всё presentation-only: не читает и не пишет физику, влияет только
на uniforms `mt_analog_params` двух fullscreen-проходов (`mt_analog.frag`, `mt_display.frag`,
см. camera_shaders.md §4–§5).

## 1. Композитный сигнал PAL (baseband-модель)

| Параметр | Значение | Учёт в шейдерах |
|---|---|---|
| Стандарт | PAL 625/50i, 25 кадров/с (50 полей/с) | pass 3: интерлейс-мерцание поле/кадр |
| Строка | 64.0 мкс (15.625 кГц), активная 52.0, гашение 12.0 | 720 px растра = 13.85 px/мкс; hash строки |
| Активный растр | 720×576 (4:3) | ROI OSD; на 1280×720 растягивается (STRETCH) |
| Яркость Y | полоса 0–5.5 МГц, BT.601 | широкополосный канал, 1 tap |
| Хрома U/V | полоса 0–1.3 МГц; поднесущая 4.43361875 МГц | blur-3 в pass 2, `chroma_bleed`; фаза не моделируется |
| Дискретизация | 13.5 МГц (BT.601), 720 отсчётов/строку | 1280×720 FBO = ресемплинг с NEAREST-краем |
| Синхросигнал | строчные/кадровые импульсы | потеря: jitter, tear, roll, freeze, snow |

Модель намеренно baseband: детектор VRX уже дал YUV, шейдер вносит эффекты Composite.
Не моделируются фаза поднесущей (цветовой «дождь» заменён хромным шумом ×1.6), звук,
телетекст. Отношение полос `5.5/1.3 ≈ 4.2` px → гаусс-3 по горизонтали (0.25/0.5/0.25)
для U,V при `u_sig.z = chroma_bleed` (camera_shaders.md §4); ringing — перерегулирование
фронта Y: `y' = clamp(y + 1.5·ringing·(y − y_blur), 0, 1.15)` (см. §4).

## 2. Радиотракт: LOS, Friis, Fresnel, поляризация, multipath

### 2.1 Геометрия и LOS

«Дом» — `home_pos` и ориентация антенны `pilot_rot`; антенна дрона — вертикаль корпуса
(ось `−down` в FRD, задаётся `drone_rot`). Трассировка — 1 центральный луч + до
`fresnel_samples` (1 или 4) лучей в первой зоне Френеля через `mt_link_occlusion_fn`
(BSP-рей Agent 05, без аллокаций, `≤ 1 + fresnel_samples` вызовов на кадр);
`obstruction` — перекрытие луча, `fresnel_clearance ∈ [0,1]` — доля свободной зоны.

### 2.2 Бюджет звена (дБ, дБм)

    FSPL(dB) = 32.44 + 20·log10(d_km) + 20·log10(f_MHz)     (d_eff = d / range_scale)
    N(dBm)   = −174 + 10·log10(B_Hz) + NF_dB
    Pr(dBm)  = Ptx + Gtx + Grx − L_cable − FSPL − L_pol − L_obstr + fade
    SNR(dB)  = Pr − N

5.8 ГГц, VRX по умолчанию: `FSPL(1 км) = 107.71 дБ`, `N = −100.97 дБм` (B = 8 МГц,
NF = 4 дБ). При Gtx = Grx = 2 дБи, L_cable = 0.5 дБ:

| Ptx | Pr на 100 м | SNR 100 м | Pr на 1 км | SNR 1 км | Предел SNR = 6 дБ | С `range_scale=0.35` |
|---|---|---|---|---|---|---|
| 25 мВт (14 дБм) | −70.2 дБм | 30.8 дБ | −90.2 дБм | 10.8 дБ | 1.73 км | 0.61 км |
| 500 мВт (27 дБм) | −57.2 дБм | 43.8 дБ | −77.2 дБм | 23.8 дБ | 7.72 км | 2.70 км |

`range_scale < 1` укорачивает звено (FSPL на `d / range_scale`); 0.35 учитывает реальные
«палочки» 2 дБи, корпус и поляризацию. `SNR ≥ MT_LINK_SNR_CLEAN_DB = 38` — «чисто»; ниже
`MT_LINK_SNR_USABLE_DB = 6` — нечитаемо. Флаги `MT_LINKF_LOS`, `MT_LINKF_FRESNEL_BLOCKED`,
`MT_LINKF_POL_MISMATCH`, `MT_LINKF_MULTIPATH`, `MT_LINKF_OVER_RANGE`, `MT_LINKF_NO_ANTENNA`.

### 2.3 Зона Френеля (ножевая дифракция)

    F1(м) = 17.32 · sqrt(d1_km·d2_km / (f_GHz·d_km))     (середина 1 км: 3.60 м)
    c = h_clear / F1,   v = −√2·c
    L_F(dB) = max(0, 6.9 + 20·log10( sqrt((v−0.1)² + 1) + v − 0.1 ))   (ITU-R P.526)
    L_obstr = 28 · obstruction^1.3 дБ (полное перекрытие → −28 дБ)

`fresnel_clearance = clamp(c/0.6, 0, 1)` — при `c ≥ 0.6` зона свободна.

### 2.4 Поляризация и многолучёвость (multipath)

    pol_cos = |dot(axis_drone, axis_pilot)|
    L_pol   = −20·log10(max(pol_cos, 0.05)) + pol_loss_linear_db·[круговая↔линейная]

`pol_loss_linear_db = 3.0` дБ. Многолучёвость — двухлучевая модель + переотражения:
`Δd = 2·h_tx·h_rx / d_eff`, `λ = 0.0517 м`, `φ = 2π·Δd/λ` (`mt_sin/mt_cos`, без libm):

    fade_dB = −multipath_gain · 9.0 · (0.5 − 0.5·cos φ)         (глубина 0..−9 дБ)
    τ_echo  = Δd/c + 0.25 мкс                                   (эхо тракта/кабеля)
    ghost_offset_px = clamp(τ_echo · 13.85 px/мкс, 2, 24)       (растр 720 строк)
    ghost   = clamp(multipath_gain · (0.5 + 0.5·cos φ), 0, 1)

`MT_LINKF_MULTIPATH` — при `fade_dB < −3 дБ` или `ghost > 0.15`. В pass 2 GHOST читает
`u_tex` со сдвигом `ghost_offset_px` и смешивает `0.6·ghost`.

## 3. SNR → визуальные эффекты (`mt_analog_from_link`)

Пороги по умолчанию (`mt_analog_tuning`, float, дБ): `noise_floor = 30`, `chroma_loss_db = 26`,
`sync_start_db = 22`, `freeze_start_db = 18`, `snow_start_db = 15`; `agc_attack_s = 0.25`,
`agc_release_s = 1.20`, `max_freeze_s = 0.30`.

```
noise        = clamp((noise_floor − snr) / (noise_floor − snow_start_db), 0, 1)   // 30→0, 15→1
chroma_bleed = clamp((chroma_loss_db − snr) / (chroma_loss_db − freeze_start_db), 0, 1) // 26→0, 18→1
saturation   = 1 − 0.85·clamp((chroma_loss_db − snr) / 8, 0, 1)
ringing      = 0.55·noise + 0.35·chroma_bleed
sync_jitter  = clamp((sync_start_db − snr) / 7, 0, 1)                              // 22→0, 15→1
tear         = 0.03·sync_jitter²                                                  // доля рваных строк/кадр
roll_lines_s = 40·sync_jitter²                                                    // проскальзывание кадровой синхры
freeze       = clamp((freeze_start_db − snr) / 4, 0, 1)                           // hold ≤ 0.30 с
snow         = clamp((snow_start_db − snr) / 11, 0, 1)                            // 15→0, 4→1
vignette     = 0.35 + 0.25·snow
```

| SNR, дБ | noise | chroma | sync/tear | freeze | snow | Что видит пилот / задержка |
|---|---|---|---|---|---|---|
| ≥ 38 | 0 | 0 | 0 | 0 | 0 | чистая картинка, цвета полные, 0 мс |
| 30–38 | 0–0.25 | 0 | 0 | 0 | 0 | лёгкое зерно в тенях, «живой» аналог |
| 26–30 | 0.25–0.4 | 0–0.5 | 0 | 0 | 0 | хрома плывёт по краям, цветной шум |
| 22–26 | 0.4–0.6 | 0.5–1.0 | 0–0.2 | 0 | 0 | цвет уходит (sat 0.5–0.8), строки дышат |
| 18–22 | 0.6–0.75 | 1.0 | 0.2–0.6 | 0–1 | 0.15–0.55 | ч/б, рябь, «заморозка» до 0.30 с (латентность +0…300 мс) |
| 15–18 | 0.75–1.0 | 1.0 | 0.6–1.0 | 1.0 | 0.55–0.85 | снег, ролл кадра, заморозки 0.30 с, синхра рвётся |
| 4–15 | 1.0 | 1.0 | 1.0 | 1.0 | 0.85–1.0 | почти полный снег, цвет потерян, кадр «плывёт» |
| < 4 | 1.0 | 1.0 | 1.0 | 1.0 | 1.0 | белый шум; OSD просвечивает (реалистичный режим), в «читаемом» — чёткий |

«Заморозка» — через `freeze_state`: при `snr < freeze_start_db` кадр держится
`max_freeze_s·freeze` секунд, затем синхра восстанавливается; в рендере это пропуск pass 2
и повтор FBO B (0 ALU fullscreen). «Задержка» в таблице — задержка обновления от удержания
кадра (0…300 мс), а не физическая задержка тракта.

## 4. Шум, AGC и артефакты: формулы

- **AWGN**: зерно `n = hash21(px + u_frame)` — детерминированный hash по пикселю и кадру
  (не wall clock); `noise_seed ∈ [0,1)` из счётчика кадров. `ng = noise·(0.6 + 0.5·n2)`;
  яркость `y += (n − 0.5)·ng`; хрома `u,v += (n' − 0.5)·ng·1.6` (шумит в 1.6× сильнее).
- **AGC** приёмника: `target = clamp(0.45 / mean_luma, 0.70, 1.40)`; `g += (target − g)·(1 −
  exp(−dt_s/τ))` с детерминированным `mt_exp`, `τ = agc_attack_s` при `target > g`, иначе
  `agc_release_s`, `dt_s = 1/fps`. Выход: `rgb *= g`, мягкий клип `1 − pow(1 − rgb, 1/g)`,
  кламп `0..1`. При `snow > 0.5` AGC уходит к 1.40 → снег ярче, остатки контрастнее.
- **Sync-рябь**: `u_ghost.z = sync_jitter`, сдвиг строки `Δu = 0.015·sync_jitter·(h1 − 0.5)`;
  `tear` — доля рваных строк, ролл `u_disp.x` — фазовый сдвиг `roll_lines_s/60` (шов 1.5 %).
- **CA, виньетка, грязь** — не от SNR (`chroma_shift_px`, `vignette`, `dirt` при `MT_POSTF_DIRT`).

## 5. Бюджет GPU: 2 fullscreen-прохода и фолбэки Low

| Проход | Профиль | Формат | ALU/px | fetch/px | 8600 GT, 720p (0.9216 Mpx) |
|---|---|---|---|---|---|
| pass 2 `mt_analog.frag` | LOW | RGBA8 | 14 | 1 | 1.1 мс ALU + 0.2 мс tex |
| pass 2 | MED | RGBA8 | 26 | 3 | 2.0 + 0.6 мс |
| pass 2 | HIGH | RGBA8 | 46 | 6 | 3.5 + 1.2 мс |
| pass 3 `mt_display.frag` | все | backbuffer | 10 | 1 | 0.8 + 0.2 мс |
| OSD quads (до/после) | — | — | ~6 + discard | 1 | 0.05–0.15 мс (osd_compositing.md) |

Fullscreen-проходов ровно **2** (`analog` + `display`), лимит CONSTRAINTS — 3; OSD и UI —
quad-батчи, не fullscreen. При `FREEZE` pass 2 пропускается → 0.8 мс. Профили задаёт
`mt_post_feature_mask(profile)` (биты `MT_POSTF_*`): LOW = `NOISE|SNOW|VIGNETTE|SCANLINES`
(1 fetch, без хромы/ringing/CA/ghost); MED += `CHROMA|RINGING|GHOST|AGC|INTERLACE|SYNC`;
HIGH += `CA|DIRT|MOTION_BLUR|ROLLING_SHUT|FREEZE`. Фолбэк без FBO (GL 2.1 без
EXT_framebuffer_object): сцена+OSD прямо в backbuffer, analog пропускается (только
`mt_display` как разметка/виньетка), `mt_post_feature_mask` даёт LOW-набор без FBO.
WebGL1: те же 2 прохода в FBO (RGBA8 core), без `textureLod`/bitwise — blink/tear/invert
считаются на CPU.

## 6. Параметры по умолчанию

| Группа | Поля | Значения по умолчанию | Диапазон/единицы |
|---|---|---|---|
| Канал | `freq_mhz` | 5800 | 5650–5925 МГц (Band E/R) |
| Канал | `tx_power_dbm` | 27 (500 мВт) | 14 / 27 / 30 (25 мВт / 500 мВт / 1 Вт) |
| Канал | `tx_gain_dbi`, `rx_gain_dbi`, `cable_loss_db` | 2.0 / 2.0 / 0.5 | 0–8 дБи (патч 5), дБ |
| Канал | `rx_noise_figure_db`, `rx_bandwidth_mhz` | 4.0 / 8.0 | 3–6 дБ / 6–20 МГц (FM) |
| Канал | `snr_usable_db`, `pol_loss_linear_db` | 6.0 / 3.0 | дБ |
| Канал | `multipath_gain`, `range_scale` | 0.35 / 0.35 | 0–1 / 0.1–1.0 |
| Канал | `fresnel_samples` | 1 | 0, 1 или 4 доп. луча |
| Приёмник | `noise_floor`, `snow_start_db`, `chroma_loss_db` | 30 / 15 / 26 дБ | `mt_analog_tuning` |
| Приёмник | `sync_start_db`, `freeze_start_db` | 22 / 18 дБ | — |
| Приёмник | `agc_attack_s`, `agc_release_s`, `max_freeze_s` | 0.25 / 1.20 / 0.30 с | 0.05–2 с / 0–1 с |
| Приёмник | AGC gain | 0.70–1.40 | clamp |
| Тракт | `ghost_offset_px` | 2–24 px | растр 720 строк |
| Тракт | строка / активная часть | 64 / 52 мкс | PAL 625/50i |

Значения по умолчанию для презетов сложности; уровень/режим могут менять `tx_power_dbm`, `range_scale`, `multipath_gain`, `snow_start_db` через JSON (C9).

## 7. Детерминизм и тесты

- `mt_link_eval`, `mt_analog_from_link` не зависят от wall clock: вход — позы, `sim_time_s`
  (фаза multipath), `dt_s = 1/60`; `agc_state`/`freeze_state` — caller-owned, сброс при старте
  уровня/реплея; `noise_seed` — функция `frame_counter`. Математика — только `mt_sin/mt_cos/
  mt_exp` (`core_math`), `float32`, фиксированный порядок; никаких `libm`, `rand()`, `getenv()`.
- Тесты: (1) золотые Pr/N/SNR для 25/500 мВт на 100 м, 1 км, 2 км; (2) «SNR →
  `mt_analog_params`» на границах 38/30/26/22/18/15/6/0 дБ; (3) монотонность `noise`,
  `snow`, `chroma_bleed`; (4) Fresnel c=0 → 6.0 дБ, c=0.6 → 0 дБ; (5) `mt_analog_defaults()`
  идемпотентен, `mt_analog_clean()` → `flags=0`, `noise=snow=0`, `saturation=1`;
  (6) AGC 0.25/1.20 с на ступеньке; (7) `freeze ≤ max_freeze_s`.
