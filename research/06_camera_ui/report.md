# report.md — Agent 06: FPV Camera, OSD Renderer & Modular UI (сводный отчёт)

Модули: `mt_camera` (оптика/линза/видеоканал/аналоговые параметры) и `ui_layer` (экраны,
гараж, OSD-композит). Контракты: `mt_api_camera.h`, `mt_api_ui_layer.h`. Детали:
camera_shaders.md (шейдеры/линза), analog_link.md (RF/SNR/шум), osd_compositing.md (атлас
и композит), report_ui.md / ui_screens.md / garage_model.md / ui_assets.md (UI).
Соответствие CONSTRAINTS.md: GL 2.1/GLSL 1.20 + WebGL1 (C5), 60 FPS на 8600 GT (C3),
DAG без циклов (C8), data-driven JSON (C9), MAX7456 OSD (C10), отчёт по каркасу §7.
## 1. Решение и альтернативы

| Критерий | Значение | Вердикт |
|---|---|---|
| Проекция линзы | Equidistant `r = f·θ`; 1/3" 4.8×3.6 мм, f=2.1 мм → 131.0° H; диапазон 120–160° | принято |
| Путь сцены | Вершинный fisheye `mt_project()` в VS сцены, 1 проход, 1280×720 | принято |
| Постобработка | 2 fullscreen-прохода: `mt_analog.frag` → FBO B, `mt_display.frag` → backbuffer | принято (≤3) |
| OSD | MAX7456-сетка 30×16, атлас 256×512 R8 (128 КиБ), 12 Гц, режимы «реалистичный»/«читаемый» | принято |
| UI | Полу-immediate: арена команд ≤2048, 9 экранов, `RR_PASS_UI` после грейда | принято |
| Шрифты UI | IBM Plex Sans 16 px (256×256) + JetBrains Mono 8×16 (128×128), R8, 80 КиБ | принято |
| Гараж | 18 проверок совместимости; 5" 6S freestyle: AUW 534.7 г, T/W 11.3, mixed 3.0 мин | принято |
| Память/CPU UI | арена ~160 КиБ, 0 аллокаций в кадре; ≤ 0.6 мс/кадр x86, ≤ 3 мс WASM | принято |
| Детерминизм | камера/OSD/UI — только чтение снапшотов, таймеры по `mt_tick_t`; GL без `in/out`, bitwise, MRT, `textureLod` | принято |

| Альтернатива | Числа / ограничения | Вердикт |
|---|---|---|
| Rectilinear / equisolid / stereographic | rectilinear: сингулярность tan на 90°, не тянет 120–160°; equisolid сжимает периферию (крайние 20 % при 160°); stereographic перерастягивает край | отклонены |
| Pinhole FBO + пост-варп / cubemap 512² vs VS-fisheye | pinhole: для 8 px/deg на 160° нужен FBO 2560×1440 = 4.4× fill; cubemap 5×512² = 5 проходов сцены → ~600 draw calls > 250, 5.7 px/deg | отклонены; VS 1× fill |
| Аналог на CPU (пост-сканлайн) vs 2 GLSL-прохода | CPU: 0.92 Mpx × ~40 оп. ≈ 37 M оп/кадр + передача 3.5 МБ ×2 → > 5–8 мс/ядро; GLSL: LOW 1.3, MED 2.6, HIGH 4.7 мс (ALU+tex) | отклонён; GLSL |
| OSD по-пиксельно «как MAX7456» | 414 720 px × декод 2 бит ≈ 3–5 мс CPU/кадр; quad-атлас: 0.10–0.15 мс типично, 1–8 draw calls | отклонён; quads |
| Retained UI / ImGui-подобный | retained: аллокации узлов каждый кадр, сложные golden-тесты; ImGui: C++/RTTI, ~200–400 КиБ кода, не C17 | отклонены; полу-immediate |
| TTF в рантайме / SDF-атлас | FreeType ~300–600 КиБ кода + 550 КиБ TTF + hitch первого кадра; SDF 512 КиБ VRAM, smoothstep на low-end GL2.1 | отклонены; битмап-атлас 80 КиБ |
## 2. Архитектура

```mermaid
flowchart LR
  PH["core_physics: cp_state"] -->|read-only| CAM
  FC["fc_sitl: fc_osd_frame 30x16"] -->|read-only| OSD
  HID["platform_hid: mt_input_sample"] -->|ui_update / ui_input_key| UI
  APP["mt_app: цикл, тик 8000 Гц"] --> CAM["mt_camera: lens/view/link/analog"]
  APP -->|ui_frame_in| UI["ui_layer: экраны, гараж, HUD"]
  APP -->|fc_osd_frame| OSD["ui_layer: OSD compositor 12 Гц"]
  CAM -->|mt_cam_view, mt_analog_params| RR["render_retro"]
  OSD -->|OSD quads realistic| RR
  RR -->|FBO A: scene VS-fisheye -> OSD -> pass2 analog| DSP["FBO B -> pass3 display"]
  DSP -->|backbuffer| UI
  UI -->|rr_draw_list RR_PASS_UI| RR
  UI -->|pending_request| APP
```

Конвейер кадра: `VS-fisheye (линза, Brown-Conrady, rolling-shutter)` → FBO A (сцена) →
OSD «реалистичный» вжигается в A → pass2 analog → FBO B → pass3 display → backbuffer →
OSD «читаемый» + UI → present. Ни один модуль 06 не вызывает `cp_*`/`fc_*`; обратная
связь только через `pending_request` (маска `UI_REQ_*`), исполняет mt_app.
## 3. API-контракт (сводка; полные заголовки — в файлах)

**`mt_api_camera.h`** (367 строк, префиксы `mt_lens_`, `mt_cam_`, `mt_link_`, `mt_analog_`,
`mt_post_`). Типы: `mt_lens_desc` :130, `mt_cam_rig` :152, `mt_cam_vib_state` :173,
`mt_cam_view` :181, `mt_link_desc` :265, `mt_video_link` :285, `mt_analog_tuning` :312,
`mt_analog_params` :323; enum `mt_lens_model` :72, `mt_aspect_mode` :81, `mt_post_profile` :88.

```c
void      mt_lens_default(mt_lens_desc* d);                          /* :213 */
mt_status mt_lens_solve(mt_lens_desc* d, char* err, size_t err_cap);  /* :218 */
float mt_lens_focal_from_hfov(mt_lens_model, float hfov_deg, float sensor_w_mm); /* :221 */
float mt_lens_hfov_from_focal(mt_lens_model, float focal_mm, float sensor_w_mm); /* :222 */
void mt_lens_mm_to_ndc(const mt_lens_desc*, float xmm, float ymm, float* nx, float* ny); /* :227 */
int  mt_lens_ndc_to_mm(const mt_lens_desc*, float nx, float ny, float* xmm, float* ymm); /* :229 */
void mt_lens_dir_to_ndc(const mt_lens_desc*, mt_vec3 dir, float* nx, float* ny); /* :235 */
int  mt_lens_ndc_to_dir(const mt_lens_desc*, float nx, float ny, mt_vec3* dir);  /* :237 */
void      mt_cam_build_view(mt_cam_view* out, const mt_lens_desc* lens, const mt_cam_rig* rig,
                            const mt_pose* pose, const mt_vec3* ang_vel_frd,
                            const mt_cam_vib_state* vib, float fps, int w, int h);      /* :244 */
void mt_cam_vib_init(mt_cam_vib_state* v); void mt_cam_vib_step(mt_cam_vib_state* v, const mt_cam_vib_in* in, float dt_s); /* :256-257 */
void mt_cam_make_view_matrix(float out[16], mt_vec3 pos, mt_quat rot_cam_to_world); /* :261 */
mt_status mt_link_eval(mt_video_link* out, const mt_link_desc* d, mt_vec3 drone_pos,
                       const mt_quat* drone_rot, mt_vec3 home_pos, const mt_quat* pilot_rot,
                       mt_link_occlusion_fn occ, void* occ_ctx, float sim_time_s);     /* :302 */
void mt_analog_defaults(mt_analog_tuning* t); void mt_analog_clean(mt_analog_params* p); /* :343-344 */
void mt_analog_from_link(mt_analog_params* out, const mt_video_link* link, const mt_analog_tuning* t,
                         float dt_s, float* agc_state, float* freeze_state);            /* :345 */
uint32_t mt_post_feature_mask(mt_post_profile p); float mt_cam_equiv35_mm(float f_mm, float diag_mm); /* :353,358 */
void mt_cam_fov_string(const mt_lens_desc*, char* buf, size_t cap, int lang_ru); /* :361 */
```

**`mt_api_ui_layer.h`** (841 строка, префикс `ui_`, без GL). Типы: `ui_result` :93, `ui_screen`
:111 (0..5 baseline + 6..8 `RESULTS/RECORDS/SETTINGS`), `ui_state` :179 (5 полей baseline
сохранены, `offsetof` :212), `ui_config` :333, `ui_theme` :355, `ui_event` :316,
`ui_input_frame` :284, `ui_frame_in` :488, `ui_record` :432, `ui_flight_result` :458,
`ui_settings` :513, типы гаража :595–719.

```c
ui_ctx*   ui_create(const ui_config* cfg, const mt_alloc* alloc); void ui_destroy(ui_ctx*); /* :375-376 */
ui_result ui_state_init(ui_ctx*, ui_state*);  uint64_t ui_state_hash(const ui_state*);      /* :378-380 */
ui_result ui_update(ui_ctx*, ui_state*, const ui_input_frame*);  ui_result ui_input_key(...); /* :402,407 */
ui_result ui_go(ui_ctx*, ui_state*, ui_screen, mt_tick_t);  ui_result ui_open_modal(...);   /* :413-415 */
ui_result ui_build(ui_ctx*, const ui_state*, const ui_frame_in*);                           /* :537 */
ui_result ui_emit(ui_ctx*, struct rr_draw_list*);  ui_result ui_render_frame(...);          /* :543,546 */
ui_result ui_garage_eval(const ui_parts_catalog*, const ui_garage_assembly*, ui_garage_metrics*, ui_garage_report*); /* :816 */
ui_result ui_garage_to_cp_desc(const ui_parts_catalog*, const ui_garage_assembly*, cp_desc*, char*, size_t); /* :820 */
int ui_init(const ui_config*); void ui_input(const mt_input_sample*, ui_state*);
void ui_render(const ui_state*, const cp_state*, const fc_osd_frame*); /* baseline §9 :577-581 */
```

Владение: `ui_ctx` — создатель (`ui_create/ui_init`), `ui_state` и гаражные данные — mt_app,
`cp_state`/`fc_osd_frame`/`ui_record` — borrowed read-only на вызов/кадр. Потоки: всё
main/render, кроме чистых `ui_garage_*`, `ui_tr_static`, `ui_fmt_*`; `mt_cam_vib_step`,
`mt_analog_from_link` мутируют только caller-owned состояние. Ошибки: `mt_status` /
`ui_result` + `ui_last_error()`; в hot-path только счётчики; аллокаций в кадре/тике — 0.
Отклонение от baseline: расширены enum `ui_screen` (6..8) и `ui_state` (хвост после 5
полей); имена и семантика §9 не изменены.
## 4. Математика и алгоритмы

**Линза (equidistant):** `r = f·θ`, `f = W/(hfov_rad/2)`, `HFOV = 2·(180/π)·W/f`,
`VFOV = 2·(180/π)·H/f`, `DFOV = 2·(180/π)·D/f`; `W=2.4, H=1.8, D=3.0 мм` (1/3", 4:3),
crop `43.27/6.0 = 7.21`, equiv35 = `f·cf` (2.1 мм → 15.1 мм). Пример f=2.1 мм: HFOV =
**131.0°**, VFOV = **98.2°**, DFOV = **163.7°**. *Errata: в camera_shaders.md §1.2
VFOV/DFOV неверны (103.9°/143.3° для 2.1 мм); истина — формулы выше и `mt_lens_solve()`.*
При HFOV > 144.0° (`θ_corner = 0.625·hfov_rad > π/2`) углы сенсора смотрят назад:
DFOV = `2π − 2θ_corner` (160° → 160.1°), вершины за глазом выталкиваются (`rs = f·1.9`)
и режутся near. Альтернативы: rectilinear `f·tanθ`, equisolid `2f·sin(θ/2)`,
stereographic `2f·tan(θ/2)`; обратные `atan(r/f)`, `2·asin(r/2f)`, `2·atan(r/2f)`.

**Brown-Conrady (в VS):** `n = s/D`, `r² = n·n`, `rad = 1 + k1·r² + k2·r⁴`,
`tang = (2p1·nx·ny + p2(r² + 2nx²), p1(r² + 2ny²) + 2p2·nx·ny)`, `n' = n·rad + tang`,
`ndc = n'·D·(ndc_per_mm_x, ndc_per_mm_y)`. Дефолт `k1=−0.015, k2=0.004, p1=p2=0` (калибруется,
`k=0` отключает); инверсия для CPU-пикинга — 1–2 итерации Ньютона по `r' = r(1+k1r²+k2r⁴)`.

**Rolling shutter (shear в VS сцены, 2 ALU):** `roll_shear = ω_yaw·readout_s·A/(hfov_rad/2)`,
`roll_shift_y = ω_pitch·readout_s·B/(vfov_rad/2)`, `A=B=0.5`; `ndc.x += roll_shear·ndc.y`,
`ndc.y += roll_shift_y`. Пример: ω=2 рад/с, readout=1/90 с, hfov/2=1.143 рад → shear=0.0097
NDC → 6.2 px у края (размах 12.4 px); до композита, OSD не искажается. Motion blur —
глобальный сдвиг `u_motion`, 4 тапа в pass 3.

**Вибрация:** `amp` ∝ RPM²·cmd; фазы `phase[4]` — фикс. dt; подвес — пружина-демпфер
`sway_x/y` (импульс по `contact_flags`); состояние идёт в `mt_cam_build_view`.

**Радиоканал и SNR:** `FSPL = 32.44 + 20log10(d_km) + 20log10(f_MHz)`,
`N = −174 + 10log10(B_Hz) + NF`, `SNR = Ptx + Gtx + Grx − L_cable − FSPL − L_pol − L_obstr
+ fade − N`, `d_eff = d/range_scale`; Френель `F1 = 17.32√(d1d2/(f_GHz·d))`, ножевая
дифракция ITU-R P.526 `L_F = 6.9 + 20log10(√((v−0.1)²+1)+v−0.1)`, `v = −√2·h/F1`;
поляризация `−20log10(max(|cos|,0.05))`; multipath `fade = −9·g·(0.5−0.5cos(2πΔd/λ))`,
`Δd = 2h_th_r/d`, `λ = 0.0517 м`; эхо `τ = Δd/c + 0.25 мкс → ghost_px = clamp(13.85·τ_µs, 2, 24)`.
Числа и таблица «SNR → эффекты» — analog_link.md §2–§3.

**OSD:** `u0 = (16·cx + 2)/256`, `v0 = (32·cy + 7)/512`, `du = 12/256`, `dv = 18/512`;
защёлка 12 Гц `T_k = floor(2000k/3)` (666/667/667 тиков); blink 2 Гц — полупериод 2000
тиков (250 мс); 2-битный код в R8 = `code·85` (0/85/170/255), декод тремя
`step(0.1667/0.5/0.8333)`. ROI 720×576: ячейка 24×36 px (масштаб 2); safe area 80 % =
колонки 3..26, ряды 2..13; снап границ к целым px + NEAREST.

**Гараж:** `n_max = kv·V_full·0.66`; `T = C_T·ρ·n²·D⁴`, `P = C_P·ρ·n³·D⁵/(η·1e-2)`;
`T/W = 4T/(m_auw·g)`; `τ_hover = √(1/T_W)`; `I(τ) = i0 + (I_peak−i0)τ³`;
`t_mix = 60·cap_ah/(4·I(0.55))`. Эталон 5" 6S: `n=29106 об/мин`, `T=14.77 Н`, `T/W=11.3`,
`hover=29.8 %`, `I_peak=130 А`, `t_mix=3.0 мин`, `P_in=784 Вт/мотор`.
## 5. Данные и форматы

| Объект | Формат / значения по умолчанию |
|---|---|
| `mt_lens_desc` | equidistant, `hfov_deg=131.0` (допуск 120–160), `4.8×3.6 мм`, zoom 1, `k1=−0.015, k2=0.004, p1=p2=0`, `aspect=STRETCH`; производные: f=2.1 мм, VFOV 98.2°, DFOV 163.7°, cf 7.21, equiv35 15.1 мм |
| `mt_cam_rig` | tilt 30° (0..60), roll_offset 0, mount (0,0,0), `shutter_s=1/120`, `readout_s=1/90`, `vib_gain=0.5`, flags 0 |
| `mt_link_desc` | 5800 МГц, 27 дБм (500 мВт), G 2/2 дБи, cable 0.5 дБ, NF 4 дБ, BW 8 МГц, usable 6 дБ, pol 3 дБ, multipath 0.35, range_scale 0.35, fresnel_samples 1 |
| `mt_analog_tuning` | 30/26/22/18/15 дБ (noise/chroma/sync/freeze/snow), AGC 0.25/1.20 с, max_freeze 0.30 с; gain 0.70–1.40 |
| `fc_osd_frame` (baseline) | 30×16 `ch`+`attr`, `seq`, `mode` (0 MAX7456, 1 MSP DP); attr: `[1:0]` font, `[6]` blink, `[7]` invert |
| `.mcm` → атлас OSD | `.mcm` 256×64 Б = 16 384 Б (54 Б данных: 18 строк × 3 Б, 12 px × 2 бит; +10 Б паддинг) → атлас 256×512 R8/GL_ALPHA, 128 КиБ; 16×16 ячеек 16×32, глиф 12×18 в (2,7), NEAREST |
| Атласы UI | `ui_font` 256×256 R8 64 КиБ (197 глифов: ASCII 95 + RU 66 + знаки 36); `ui_font_mono` 128×128 R8 16 КиБ; `ui_panels` 128×32 RGBA4444 8 КиБ (4 панели 9-slice, inset 8); `ui_icons` 128×128 RGBA4444 32 КиБ (48 иконок 16×16); палитра 26 цветов → 32-слотовая |
| JSON / бинарные | `drone_preset.schema.json` (JSON Schema 2020-12, `format_version: 1`); `settings_ui.json`; `assets/ui/manifest.json` (`format_version: 1`, хеши атласов); метрики `MTUF` v1 (advance uint8[256], line_height 22, small 12); `static_assert` layout (R12), константы `mt_constants.h` (R13) |
## 6. Бюджеты и производительность

Модель G84: 0.9216 Mpx (1280×720), 12 GALU/s, 4.5 Gbilinear/s, 22.4 ГБ/с. Оценка
аддитивная (ALU+tex) — консервативная; в camera_shaders.md §7 принято 4.8 мс для High.

| Эффект / проход | ALU/px | fetch/px | ALU + tex, мс | Профиль |
|---|---|---|---|---|
| pass2 analog LOW: noise + vignette + snow | 14 | 1 | 1.1 + 0.2 = 1.3 | LOW, WebGL1 |
| pass2 analog MED: +chroma, ringing, ghost, AGC, sync | 26 | 3 | 2.0 + 0.6 = 2.6 | MED (дефолт 8600 GT) |
| pass2 analog HIGH: +CA, dirt, snow, freeze | 46 | 6 | 3.5 + 1.2 = 4.7 | HIGH |
| pass2 TECH: все + telecine | 60 | 7 | 4.6 + 1.4 = 6.0 | выкл. по умолчанию |
| pass3 `mt_display.frag`: scanlines, interlace, curve | 10 | 1 | 0.8 + 0.2 = 1.0 | все |
| OSD quads (12 Гц, 100–160 глифов / max 480) | ~6 + discard | 1 | 0.10–0.15 (max ≤ 0.5) | все |
| FREEZE (пропуск pass2) | 0 | 0 | 0 | при удержании |
| UI build+emit (CPU) | — | — | 0.6 мс x86 / ≤ 3 мс WASM | все |

Итог кадра 60 FPS (16.7 мс): сцена 7–9 мс (Agent 05) + наш конвейер 2.3–5.9 мс
(analog+display+OSD) + UI 0.6 мс + физика/аудио/компоновка ≈ **12–15.5 мс** (запас
≥ 1.2 мс на High). Draw calls: сцена ≈120 + OSD 1 (≤8 при смеси `(font,invert)`) +
2 fullscreen + UI ≤12 = **≤142 < 250**; fullscreen-проходов **2 ≤ 3**. VRAM: FBO A+B+
depth24 ≈ 10.1–10.7 МБ (render targets, не буферы 8 МБ — фиксируется за Agent 05);
атласы OSD+UI ≈ 250 КиБ; RAM UI-арена ≈ 160 КиБ, OSD double buffer 1.9 КиБ.
Профили: LOW — `NOISE|SNOW|VIGNETTE|SCANLINES` (1 fetch, без analog-FBO); MED —
+`CHROMA|RINGING|GHOST|AGC|INTERLACE|SYNC`; HIGH — +`CA|DIRT|MOTION_BLUR|ROLLING_SHUT|FREEZE`;
WASM: CPU 3–5× учтён профилем LOW (compact UI, без анимаций, ≤ 3 мс).
## 7. Детерминизм

Камера, линза, RF-расчёт, аналоговые параметры, OSD и UI — **presentation-only**: читают
`cp_state` и `fc_osd_frame` (borrowed), не вызывают `cp_*`/`fc_*`, не пишут в снапшоты;
`cp_state_hash` от них не зависит. Все таймеры — тики `mt_tick_t`: `ui_ms_to_ticks(ms) =
ms·8000/1000` (дебаунс 30 мс = 240 тиков, автоповтор 400/90 мс = 3200/720 тиков, курсор
500 мс = 4000 тиков), защёлка OSD `floor(2000k/3)`, blink `tick/2000`. Шум — `hash21(px +
frame_counter)`, без wall clock; `agc_state`/`freeze_state` сбрасываются при старте
уровня/реплее; в реплее `dt_s = 1/60`. Математика: `core_math` полиномы (`mt_sin/cos/exp/
atan`), `float32`, фиксированный порядок; в UI — только `+ − * /`, сравнения и целое
форматирование (`ui_fmt_*`); запрещены `rand()`, `time()`, `getenv()`; 0 аллокаций в
тике/кадре; указатель мыши исключён из `ui_build_hash`.

Тесты: (1) golden Pr/N/SNR и «SNR → `mt_analog_params`» на границах 38/30/26/22/18/15/6/0 дБ,
Fresnel c=0→6.0 дБ, c=0.6→0 дБ; (2) `mt_lens_solve`: f↔HFOV round-trip 4 моделей, 2.1 мм
= 131.0°/98.2°/163.7°, NDC↔dir < 1e-4; (3) OSD: `.mcm`→атлас golden xxHash64, UV глифов
0/1/15/16/255, защёлка 666/667/667, blink на тиках 0/2000/4000, safe-area (колонки 2,27,
ряды 1,14 вне); (4) `ui_build_hash` golden для 9 экранов на x86 и WASM-эмуле; (5) ФСМ:
≥25 переходов + 6 модалок, трейс `ui_poll_events`; (6) гараж: golden 5" 6S (T/W 11.3,
hover 29.8 %, 3.0 мин) и все 18 проверок на сломанных сборках; (7) `ui_test_pressure` до
4096 команд → `UI_ERR_OVERFLOW` при strict; (8) `static_assert` `offsetof(ui_state, ...)`;
(9) переключение профилей/режимов камеры/UI не меняет `cp_state_hash` реплея (R10, R15).
## 8. Риски

| Риск | Вероятность | Влияние | Смягчение |
|---|---|---|---|
| Ошибка VFOV/DFOV в camera_shaders.md §1.2 (выявлена: 103.9°/143.3° вместо 98.2°/163.7°) | уже есть | среднее: неверный UI-гараж и тесты | исправить таблицу по формулам §4; эталон — `mt_lens_solve()` + golden-тест |
| HFOV > 144°: углы сенсора за 90°, DFOV разворачивается; треугольники > 100° клипаются | средняя | высокое: дыры/артефакты fisheye | тесселяция near-поля ≤ 1.5 м (контракт с Agent 05), push-out вершин `rs=f·1.9`, пресет 160° помечен «продуктовый» |
| FBO A+B+depth (~10.1–10.7 МБ) против строки бюджета «буферы 8 МБ» | средняя | среднее: не пройти бюджет | согласовать с Agent 05: render targets не буферы; LOW-фолбэк: без FBO B / аналог в backbuffer |
| R8/`GL_R8` не core в GL 2.1 и WebGL1 | высокая (техн.) | среднее: OSD не грузится | ветка `GL_ALPHA`/`LUMINANCE` (`.a` vs `.r`), макрос компиляции, тест на WebGL1 |
| «Реалистичный» OSD тонет в снеге при SNR < 15 дБ | средняя | среднее: теряется телеметрия | «читаемый» режим `RR_FLAG_OSD_READABLE` после pass3; переключатель в настройках |
| До 8 батчей OSD при смеси `(font, invert)` | низкая | низкое: +7 draw calls | группировка по ключу, типично 1–2; запас 250−142 = 108 |
| Переполнение UI-списка 2048 команд на сложном экране | низкая | среднее: пропажа UI | `UI_CFG_STRICT_CMDS` в CI, замер на каждом экране, лимит rr 4096 |
| Рассинхрон `cms_active` (FC вышел из CMS, UI не заметил) | средняя | высокое: UI «съедает» стики | приоритет модалка > CMS > полёт, `ui_input_reset`, таймаут CMS 2 с + toast |
| WASM: CPU UI ≤ 3 мс и OSD 12 Гц на слабом устройстве | средняя | среднее: < 60 FPS | профиль LOW (compact, без анимаций), headless-замер `perf_cpu_us` в CI |
| Лицензии шрифтов OFL в дистрибутиве | низкая | юридическое | TTF не поставляются, OFL-тексты в пакете, CI-проверка наличия |
| Стоимость BSP-лучей `mt_link_occlusion_fn` на кадр | низкая | низкое: CPU-всплеск | ≤ 1 + 4 вызова на кадр, коллбэк без аллокаций, результат кэшируется на кадр |
## 9. План работ (оценка — агентские дни)

| Этап | Содержание | Критерий готовности | Дни |
|---|---|---|---|
| M1. Оптика и камера | `mt_lens_*`, `mt_cam_view`, `mt_cam_build_view`, вибрация, тесты round-trip | golden FOV/f для 4 моделей; NDC↔dir < 1e-4; `mt_lens_solve` errata-тест | 2.0 |
| M2. Радиоканал и SNR | `mt_link_eval` (Friis/Fresnel/pol/multipath), `mt_analog_from_link`, AGC/freeze | golden Pr/SNR; таблица порогов; Fresnel c=0/0.6; `mt_analog_clean` | 2.0 |
| M3. Аналоговые шейдеры | VS-fisheye + Brown-Conrady + rolling shutter; `mt_analog.frag` (LOW/MED/HIGH), `mt_display.frag` | замер 8600 GT/софт-рендер: High ≤ 5.9 мс, LOW ≤ 2.5 мс; 2 fullscreen-прохода | 2.0 |
| M4. OSD-композит | `gen_osd_atlas` (.mcm→256×512), UV, 12 Гц latch, attr/blink/invert, safe area, 2 режима | golden hash атласа; UV/защёлка/blink-тесты; «читаемый» и «реалистичный» на одном буфере | 2.0 |
| M5. UI-ассеты | `gen_ui_font` (197 глифов), `gen_ui_icons` (48), 9-slice, палитра, manifest | CI: покрытие всех строк `ui_screens.md`, хеши атласов, OFL-тексты в пакете | 1.5 |
| M6. UI-ядро и экраны | `ui_ctx`, ввод/дебаунс, `ui_build/emit`, 9 экранов, локализация RU/EN, гараж (18 проверок) | golden `ui_build_hash`; ФСМ ≥25 переходов; 5" 6S проходит `can_fly`; 0 аллокаций | 6.0 |
| M7. Интеграция и CI | хуки mt_app, FBO-цепочка с Agent 05, WebGL1-сборка, headless-тесты, профили LOW/MED/HIGH | зелёная CI-матрица x86_64/WASM; хеши совпадают; draw calls ≤ 142; пакет < 100 МБ | 2.5 |
| **Итого** | | | **18.0** |

Зависимости: Agent 05 — `rr_draw_list_*`, `RR_PASS_UI`, FBO-проходы и коллбэк BSP-луча;
Agent 02 — `fc_osd_frame` и флаг CMS; Agent 03 — номера пресетов мотора/пропа/АКБ для
гаража; Agent 07 — `mt_input_sample` для навигации UI.
## 10. Источники

- CONSTRAINTS.md §1–§8; INTERFACES_BASELINE.md §0, §7, §9; файлы Agent 06 в этой папке:
  camera_shaders.md, analog_link.md, osd_compositing.md, report_ui.md, ui_screens.md,
  garage_model.md, ui_assets.md, `mt_api_camera.h`, `mt_api_ui_layer.h`.
- PAL 625/50i, 720×576, 13.5 МГц, BT.601 — ITU-R BT.470/BT.601; ножевая дифракция —
  ITU-R P.526; Friis — свободное пространство.
- MAX7456 / Betaflight `.mcm`: 256 глифов 12×18, 2 бит/пиксель, 54 Б данных + 10 Б
  паддинг = 64 Б (сверить с даташитом перед релизом — **непроверено по PDF**).
- Шрифты: IBM Plex Sans, JetBrains Mono, Inter — SIL OFL 1.1; Roboto Mono — Apache-2.0
  (тексты лицензий включаются в пакет).
- Пресеты гаража (2306-1750, 51466, 6S 1300) — Agent 03; тепловые коэффициенты 2.2 и
  1.2 К/Вт **не проверены стендом**.
- `render_retro` v0.2 (Agent 05): `RR_PASS_UI`, `RR_MAX_DRAW_CMDS=4096`, `rr_draw_list_*`,
  `rr_upload_texture` — по `mt_api_render_retro.h` (**сверка с финалом обязательна**).
- 8600 GT — аналитическая модель G84 (12 GALU/s, 4.5 Gbilinear/s, 22.4 ГБ/с), подтвердить
  замером на референсе/софт-рендере (C3).
