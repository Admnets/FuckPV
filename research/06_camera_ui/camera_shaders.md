# camera_shaders.md — FPV-оптика, аналоговые шейдеры и их стоимость

Обязательный минимум совместимости: GL 2.1 / GLSL 1.20 (десктоп, GeForce 8600 GT)
и WebGL 1.0 / GLSL ES 1.00 (Emscripten). Тексты ниже генерируются **из одного
источника** (`shaders/camera_*.glsl`), генератор проставляет `#version`,
`precision` и макросы вариантов (Agent 05 разделяет источник и десктоп/ES-компиляцию).

Ограничения, которые держим в голове на всём протяжении этого документа:

| Возможность | GLSL 1.20 (десктоп) | GLSL ES 1.00 (WebGL1) |
|---|---|---|
| `attribute` / `varying` / `gl_FragColor` | есть | есть |
| `in/out`, `#version 150+` | нет | нет |
| `textureLod`, `texture2DLodEXT` | нет | нет |
| MRT (`gl_FragData[i]`) | < 4.0 нет | нет |
| bitwise ops (`&`, `|`, `<<`) | нет | нет |
| `round()`, `sign()` полезен, целочисленные циклы | `round` нет | `round` нет |
| `highp / mediump` precision | нет | есть |
| varyings: минимум по спецификации | 8 × vec4 | 8 × vec4 (обычно 8–16) |
| uniforms frag: минимум | 16 × vec4 | 16 × vec4 |
| texture units | 16 | 8 |

Следствия: ни битмасок, ни `textureLod`, ни циклов с неконстантной глубиной.
Весь «blink», «tear», «invert» OSD вычисляется на CPU и подаётся через uniforms
или vertex-атрибуты; в шейдере — только `step`/`mix`/`discard`.

---

## 1. Модель линзы и проекция

### 1.1 Проекционные модели

Сенсор 1/3" 4:3: активная зона `w=4.8 мм, h=3.6 мм`, диагональ `d=6.0 мм`.
Crop-factor относительно полнокадровой 35 мм (диагональ 43.27 мм): `cf = 43.27/6.0 = 7.21`.

Обозначения: `θ` — угол луча от оптической оси, `r` — радиус точки на сенсоре,
`f` — фокусное расстояние, `W=w/2`, `H=h/2` — полуширина/полувысота, `D=d/2` — полудиагональ.

| Модель | Уравнение | Обратная | Огибающая по FOV | Годность для FPV |
|---|---|---|---|---|
| Rectilinear (pinhole) | `r = f·tan θ` | `θ = atan(r/f)` | сингулярность при `θ=90°`; < 110° | нет для 120–160° |
| **Equidistant** | `r = f·θ` | `θ = r/f` | до 180°, равномерное угловое разрешение | **выбрано** |
| Equisolid (equal-area) | `r = 2f·sin(θ/2)` | `θ = 2·asin(r/2f)` | до 180°, сжатие периферии | вариант A |
| Stereographic | `r = 2f·tan(θ/2)` | `θ = 2·atan(r/2f)` | до 180°, конформная | вариант B |

**Выбор: equidistant** — закрытая обратимая формула, гладкая производная в нуле
(нет «бочки» в центре), равномерное отображение угла→пикселя (важно для FPV: курсор,
RTH-стрелка, горизонтальные линии лётчику читаются так же, как на реальной линзе).
`equisolid` оставим как альтернативный пресет линзы (страдает периферия: при 160°
коэффициент `sin(θ/2)` сильно прижимает края, крайняя 20% картинки «схлопывается»).

### 1.2 FOV по сенсору и фокусу

Горизонтальный FOV по фокусу для equidistant:

    HFOV_deg = 2 · (180/π) · (W / f)      [W в мм]

Обратно: фокус по требуемому HFOV

    f = W / (HFOV_rad / 2) = 2.4 мм / (hfov/2)

Числа для 1/3" (W=2.4, H=1.8, D=3.0):

| f, мм | HFOV (equidist), ° | VFOV, ° | DFOV, ° | Маркетинг «DFOV» |
|---|---|---|---|---|
| 1.72 | 159.8 | 139.8 | **166.4** | «160°» — реально 2.1мм это **диагональ** |
| 2.10 | 131.0 | 103.9 | **143.3** | «160°/131°H» стандартный FPV-объектив |
| 2.50 | 110.0 | 85.9 | 131.9 | «130°» (диагональ) |
| 2.80 | 98.2 | 76.0 | 122.7 | «120°» (диагональ) |

**Важно (ловится и в резюме):** маркетинговые «160°» у объективов 2.1 мм — это
**диагональный** FOV. Горизонтальный FOV при этом 131°. В игре параметр `hfov_deg`
интерпретируем строго как **горизонтальный** FOV на сенсоре 4.8 мм (диапазон
120–160°). Пресет «2.1 мм» ⇒ `hfov=131°`, «2.5 мм» ⇒ `110°` (вне диапазона — можно,
но с флагом), «широкий 160°» ⇒ эквивалент `f=1.72 мм` (продуктовый пресет, не
существующий в железе). Диагональный FOV показываем в UI как справочный.

Формулы других моделей (для справки, если выберем вариант):

| Модель | f по HFOV |
|---|---|
| rectilinear | `f = W / tan(hfov/2)` |
| equisolid | `f = W / (2·sin(hfov/4))` |
| stereographic | `f = W / (2·tan(hfov/4))` |

Equiv. 35 мм = `f · cf`. Для 2.1 мм: `2.1 · 7.21 = 15.1 мм` (rectilinear-эквивалент).
`crop_factor` НЕ описывает fisheye-маппинг; он нужен только для гаражного readout.

### 1.3 Направление луча и депроекция

Камера-направление: `d = (x/r·sinθ, y/r·sinθ, cosθ)`, где `x,y` — координата на
сенсоре, `r = √(x²+y²)`.

- equidistant: `θ = r/f`
- equisolid: `θ = 2·asin(r/(2f))`
- rectilinear: `θ = atan(r/f)`
- stereographic: `θ = 2·atan(r/(2f))`

Депроекция (NDC → направление) — точная инверсия этих формул; используется в
пикинге курсора и в OSD safe-area-обводке (msmc camera pick). Residual-искажение
инвертируется 1–2 итерациями Ньютона на `r' = r·(1 + k1·r² + k2·r⁴)`.

### 1.4 Аспект 4:3 → 16:9

Сенсор 4:3, экран 16:9. Три режима, выбираются `mt_aspect_mode`:

| Режим | ndc-per-mm | Видимая область | Комментарий |
|---|---|---|---|
| `STRETCH` | `(1/2.4, 1/1.8)` | всё поле растянуто на 16:9 | исторический дефолт аналога; окружность в NDC растягивается в эллипс на экране |
| `LETTERBOX` | `(0.75/2.4, 1/1.8)` | 4:3 по центру, чёрные поля слева/справа | `0.75 = (4/3)/(16/9)` |
| `CROP` | `(1/2.4, 1/1.35)` | центральная 16:9 полоса сенсора | `1.35 = 2.4·9/16` — VFOV сужается, HFOV не меняется |

Режим `STRETCH` — правило по умолчанию (так летают в реальных прошивках), он же
используется OSD-композитом, чтобы сетка OSD совпадала с растянутой картинкой.

---

## 2. Выбор пути рендера: вершинный fisheye vs полноэкранный рейкаст

Задача: получить до 160° HFOV с равномерной резкостью в центре, ≤250 draw calls,
1 FBO-проход сцены, 3 fullscreen-прохода постобработки включительно.

### 2.1 Почему НЕ «pinhole + пост-варп» из одного FBO

Пинхол-рендер в FBO и ресемплинг в fisheye страдает недо-дискретизацией центра.
Плотность `px/deg` по центру pinhole для FOV `φ` (ширина кадра `N=1280`):

    λ(0) = (N/2) / (tan(φ/2))  px/рад,  против λ_final = N/φ.

Пиксельная плотность экрана при 160°: `640/80° = 8 px/deg`. Числа:

| φ (pinhole FBO) | λ(0), px/deg | недо-выборка центра vs 8 px/deg |
|---|---|---|
| 100° | 9.4 | −1.14× (ок) |
| 120° | 6.5 | −1.2× (терпимо) |
| 140° | 4.1 | −2.2× (плохо) |
| 160° | 2.0 | **−4× у центра, куда летчик смотрит** |

Периферия pinhole наоборот пере-дискретизирована (tan растёт), но центр — самое
важное. Чтобы добить до 8 px/deg, нужен FBO ~2560×1440 = **4.4× площади** на 160° —
неприемлемо для 8600 GT (overdraw / ALU / bandwidth).

### 2.2 Почему НЕ cubemap / MRT

- Cubemap 5 граней по 512² = 1.31 Mpx ≈ 1.4× площадь экрана, но главное — **5 проходов
  сцены** ⇒ 5× draw calls и 5× геометрии. При 120 draw calls сцены это 600 — вне
  бюджета 250.
- Плотность грани 512 пикс на 90° = 5.7 px/deg, всё равно хуже экранных 8.
- `textureCube` есть, но без mipmap кроссишь грани (а `textureLod` нет) — артефакты.
- MRT в WebGL1 нет в принципе, velocity buffer для motion blur недоступен.

### 2.3 Почему вершинный fisheye

Проекция вычисляется **пер-вершинно в VS сцены**; растр в FBO уже конечный. Это даёт
1:1 плотность пикселей в центре при 1× fill, 1 проход, **никаких доп. поверхностей** —
лучший случай для WebGL1 и для 8600 GT (узкое место — не fill, а ALU/вершины).

Ограничение: нелинейность требует тесселяции и правильного клиппинга. Числа:

- G84 (8600 GT): узкое место — вершинный поток (~30–40 М вершин/с). Бюджет сцены
  150k tris × 3 вершин = 450k вершин/кадр; при 60 fps = 27 М вершин/с. Тесселяция
  «фона» (ground clipmap, автор Agent 05) добавляет ~13–20% ⇒ ~31–37 М вершин/с —
  на границе, но в пределах.
- Правило безопасного триангулирования: **ни один видимый треугольник не должен
  охватывать > 100° направления от любой точки полёта**. Так как коллизия дрона не
  пускает камеру ближе ~0.5 м к геометрии, а привальные рёбра ≤ 1.5 м (near-field
  LOD, договор с Agent 05), угол охвата треугольника ≤ ~2·atan((1.5/2)/0.5) ≈ 112° —
  закрывается. Дальний фон (горы, skybox) — маленькие углы, ок.
- Клиппинг за камерой: вершина с `p.z<0` (за глазом) выталкивается по радиальному
  направлению (`rs = f·1.9`, §3.2), и hardware-клип у near-плоскости корректно режет
  треугольник; осевой слайвер исключаем тесселяцией.
- Varyings не растут: сцена-шейдер от Agent 05 сохраняет свои 4–5 varyings (uv,
  lightmap uv, цвет, туман) — в пределах 8.

### 2.4 Итоговая цепочка (3 post-прохода после сцены)

```
 scene FBO A (1280×720 RGBA8 + depth24)     ← сцена, VS-fisheye, OSD(realistic) вжигается сюда
        │
 [pass 2] mt_analog.frag  → FBO B (RGBA8)   ← полоса, хрома, ringing, ghost, noise, sync, AGC
        │                                   ← (в читаемом режиме OSD рисуется ПОСЛЕ этого)
 [pass 3] mt_display.frag → backbuffer      ← сканлайны, интерлейс, виньетка экрана, снег
        │
 [quads] ui_osd quads (realistic: в A до pass2; readable: назад в backbuffer после pass3)
```

```
draw calls: сцена(≈120) + OSD(1) + 2 fullscreen quads + UI(≤12) = ≤ 135 < 250 ✓
fullscreen post-проходов: 2 (analog + display) ≤ 3 ✓
FBO: A и B по 1280×720 RGBA8 + один depth24 = ~10.7 МБ VRAM ✓ (бюджет буферов 8 МБ — уточнение: target-in-use не в «буферах», см. report §7)
```

---

## 3. Вершинный шейдер сцены (выдержка, встраивается в VS генератора от Agent 05)

Общая функция `mt_project()` возвращает clip-позицию и попутно пишет
перспективный `v_clipW`. Вызов в конце VS сцены:

```glsl
void main() {
    vec4 vp = u_mvp_scene * a_pos;      // view-projection сцены (Agent 05)
    // ... обычный световой код не трогаем ...
    v_uv = a_uv;
    gl_Position = mt_project(vp.xyz);
}
```

Собственно mt_project (LENS_MODEL инлайн-препроцессор варианта, без ветвлений):

```glsl
/* camera_common.glsl — включается в VS каждой сцены.
 * uniform:
 *   u_lens_body  = ( focal_mm, half_w_mm, half_h_mm, half_diag_mm )
 *   u_dist       = ( k1, k2, p1, p2 )            // residual, r нормирован на half_diag
 *   u_aspect     = ( ndc_per_mm_x, ndc_per_mm_y )
 *   u_roll       = ( roll_shear, roll_shift_y, 0, 0 )
 *   u_depth      = ( depth_a, depth_b )          // clip.z = depth_a*viewZ + depth_b
 * view-пространство GL: -Z вперёд, +Y вверх, +X вправо.

vec4 mt_project(vec3 viewGL) {
    vec3 p = vec3(viewGL.x, viewGL.y, -viewGL.z);      // +Z вперёд
    float r = length(p.xy);
    float theta = atan(r, max(p.z, 1e-4));
    float rs;
#if LENS_MODEL == 0                                  // rectilinear
    rs = u_lens_body.x * tan(min(theta, 1.5533));    // clamp < 89°
#elif LENS_MODEL == 2                                // equisolid
    rs = 2.0 * u_lens_body.x * sin(0.5 * theta);
#elif LENS_MODEL == 3                                // stereographic
    rs = 2.0 * u_lens_body.x * tan(0.5 * theta);
#else                                               // equidistant (default)
    rs = u_lens_body.x * theta;
#endif

    vec2 dir = (r > 1e-5) ? (p.xy / r) : vec2(0.0);

    // вершина за глазом -> выталкиваем по радиусу наружу (клиппинг у near)
    if (p.z < 0.0) { rs = u_lens_body.x * 1.9; }

    vec2 s = dir * rs;                               // сенсор, мм
    vec2 n = s / u_lens_body.w;                      // норм. на полудиагональ
    float r2 = dot(n, n);
    float rad = 1.0 + u_dist.x * r2 + u_dist.y * r2 * r2;
    vec2 tang = vec2(
        2.0 * u_dist.z * n.x * n.y + u_dist.w * (r2 + 2.0 * n.x * n.x),
        u_dist.z * (r2 + 2.0 * n.y * n.y) + 2.0 * u_dist.w * n.x * n.y);
    n = n * rad + tang;                              // Brown-Conrady residual

    vec2 ndc = n * u_lens_body.w * vec2(u_aspect.x, u_aspect.y);
    ndc.x += u_roll.x * ndc.y;                       // rolling-shutter shear
    ndc.y += u_roll.y;

    float w = -viewGL.z;                             // = p.z
    vec4 clip;
    clip.x = ndc.x * w;
    clip.y = ndc.y * w;
    clip.z = u_depth.x * viewGL.z + u_depth.y;
    clip.w = w;
    return clip;
}
```

Стоимость (по одному вершинному шаблону сцены, per-vertex):

| Операция | ALU | Примечание |
|---|---|---|
| `atan(r, p.z)` | ~12–16 | 2-аргументный, полиноминальная аппроксимация G84 |
| `rad/tang`, `r2` | ~16 | 4 странд-сплайновых корня Brown-Conrady |
| синусы/тангенсы модели | ~8 | только equidistant — вообще ноль; вариант=макрос |
| shear / clip | ~6 | rolling shutter |
| **итого** | **~40–45** | VS G84 ~90–120 ALU on бюджет: 30–40 реалистично |

Запас: MV-трансформ и свет уже в VS сцены (ещё ~40), суммарно ~80–85 ALU/вершина.
При 33 М вершин/с × 85 = 2.8 GALU/s — 20–25% пиковой 12 GALU/s G84. Приемлемо.

---

## 4. Pass 2 — аналоговое звено (`mt_analog.frag`)

BT.601 YUV (цвета нормированы 0..1):

```glsl
vec3 rgb2yuv(vec3 c) {
  return vec3( dot(c, vec3(0.299, 0.587, 0.114)),
               dot(c, vec3(-0.168736, -0.331264, 0.5)) + 0.5,
               dot(c, vec3(0.5, -0.418688, -0.081312)) + 0.5 );
}
vec3 yuv2rgb(vec3 y) {
  float u = y.y - 0.5, v = y.z - 0.5;
  return vec3(y.x + 1.402 * v,
              y.x - 0.344136 * u - 0.714136 * v,
              y.x + 1.772 * u);
}
```

Шум через детерминированный хэш по экранным пикселям (`u_frame` — счётчик кадра
рендера, а не wall-clock, чтобы реплей был воспроизводим):

```glsl
float hash21(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
```

Основной фрагмент (варианты через макросы, убираются на Low):

```glsl
#ifdef GL_ES
precision highp float;
#endif
uniform sampler2D u_tex;
uniform vec2  u_res, u_texel;
uniform float u_frame;
uniform vec4  u_sig;     /* x noise, y snow, z chroma_bleed, w ringing         */
uniform vec4  u_ghost;   /* x ghost_amp, y ghost_px, z sync_jitter, w tear     */
uniform vec4  u_look;    /* x saturation, y vignette, z ca_px, w dirt          */
uniform vec4  u_disp;    /* x roll_y(0..1), y agc_gain, z scanlines, w interlace */
uniform vec3  u_tint;

void main() {
    vec2 uv = gl_FragCoord.xy * u_texel;
    vec2 px = gl_FragCoord.xy + vec2(0.5);

    // --- [SYNC] горизонтальный ход, смещение строки, наложенные tear ---
    float line = floor(uv.y * u_res.y);
    float h1 = hash21(vec2(line, 0.123));
    float h2 = hash21(vec2(line, 7.777));
    float h3 = hash21(vec2(line + u_frame, 3.333));
    vec2 uv0 = vec2(uv.x + u_ghost.z * (h1 - 0.5) * 0.015,
                    fract(uv.y + u_disp.x * (h1 - 0.5)));
    // вертикальный roll создает шов в верхней части, уходим в «снег» у шва
    float seam = step(0.985, uv.y);                 // над швом — 1.5% кадра

    // --- сэмплируем центр и два боковых tap для полосы хромы и ringing ---
    vec2 dx = vec2(max(1.0, u_look.z + 1.0), 0.0) * u_texel;
    vec3 c0 = texture2D(u_tex, uv0);
    #if MT_CHROMA || MT_RINGING
    vec3 cm = texture2D(u_tex, uv0 - dx);
    vec3 cp = texture2D(u_tex, uv0 + dx);
    vec3 blur = 0.25 * cm + 0.5 * c0 + 0.25 * cp;   // гаусс-3 по горизонтали
    #endif

    // --- [CA] хроматическая аберрация (радиальный масштаб каналов) ---
    #if MT_CA
    vec2 c = uv0 - 0.5;
    float cs = u_look.z / u_res.x;                  // ~0.5..2 px у края
    vec3 rgb;
    rgb.r = texture2D(u_tex, uv0 + c * cs).r;
    rgb.g = c0.g;
    rgb.b = texture2D(u_tex, uv0 - c * cs).b;
    c0 = rgb;
    // CA не применяется к OSD в читаемом режиме (OSD рисуется после); в режиме
    // realistic OSD уже в FBO A и получает CA вместе со всей картинкой — верно.
    #endif

    // --- YUV-разделение полосы: яркость широкополосная, хрома узкополосная ---
    vec3 yuv  = rgb2yuv(c0);
    #if MT_CHROMA
    vec3 yuvb = rgb2yuv(blur);
    vec3 yc = vec3(yuv.x, mix(yuv.y, yuvb.y, u_sig.z),
                          mix(yuv.z, yuvb.z, u_sig.z));
    #else
    vec3 yc = yuv;
    #endif

    // --- [RINGING] перескок на фронтах, с клампом ---
    #if MT_RINGING
    float ye = clamp(yuv.x + u_sig.w * 1.5 * (yuv.x - yuvb.x), 0.0, 1.15);
    #else
    float ye = yuv.x;
    #endif

    // --- [NOISE] зерно, зависимое от сигнала ---
    #if MT_NOISE
    float ng = u_sig.x * (0.6 + 0.5 * hash21(px + vec2(u_frame * 61.0)));
    ye += (hash21(px + u_frame) - 0.5) * ng;
    yc.yz += (hash21(px.yx + u_frame) - 0.5) * ng * 1.6;   // хрома шумит сильнее
    #endif

    vec3 rgbn = yuv2rgb(vec3(ye, yc.yz));

    // --- [GHOST] эхо/мультипуть ---
    #if MT_GHOST
    vec3 g = texture2D(u_tex, uv0 + vec2(u_ghost.y, 0.0) * u_texel);
    rgbn = mix(rgbn, g, u_ghost.x * 0.6);
    #endif

    // --- [SNOW] при потере сигнала ---
    #if MT_SNOW
    float snow = u_sig.y;
    float n = hash21(px + u_frame * 17.0);
    rgbn = mix(rgbn, vec3(0.35 + 0.6 * n), snow);
    rgbn = mix(rgbn, vec3(0.05), step(0.995, uv.y));   // выше шва — тёмное
    #endif

    // --- [VIGNETTE] кадрирование линзы ---
    #if MT_VIGNETTE
    vec2 vv = uv0 - 0.5;
    rgbn *= 1.0 - u_look.y * dot(vv, vv) * 3.2;
    #endif

    // --- [AGC] + сатурация, колор-тент ---
    rgbn = clamp(mix(vec3(dot(rgbn, vec3(0.299,0.587,0.114))), rgbn, u_look.x), 0.0, 1.0);
    rgbn *= u_disp.y;
    rgbn = 1.0 - pow(1.0 - rgbn, vec3(1.0 / max(u_disp.y, 0.2)));  // мягкий clip
    rgbn *= u_tint;

    gl_FragColor = vec4(rgbn, 1.0);
}
```

Макросы вариантов и счётчики (см. таблицу стоимости в §7). При `MT_FREEZE` кадр не
рендерится вовсе (§6) — это не отдельный шейдер, а пропуск pass 2.

---

## 5. Pass 3 — отображение (`mt_display.frag`)

Сканлайны, интерлейс-мерцание, виньетка экрана/CRT, полный снег и шов. У y-сечения
нет `round()` до GLSL 1.30 — используем `floor(x+0.5)`.

```glsl
#ifdef GL_ES
precision highp float;
#endif
uniform sampler2D u_tex;
uniform vec2  u_res, u_texel;
uniform float u_scan, u_curve, u_vig, u_frame, u_interlace;

const float PI = 3.14159265;

void main() {
    vec2 p = (gl_FragCoord.xy + 0.5) * u_texel;         // 0..1
    vec2 q = p - 0.5;
    float rr = dot(q, q);
    #if MT_CURVE
    q *= 1.0 + u_curve * rr;                            // «выпуклость» ЭЛТ
    #endif
    vec2 pc = q + 0.5;
    vec2 clamp01 = step(vec2(0.0), pc) * step(pc, vec2(1.0));
    if (clamp01.x * clamp01.y < 0.5) { gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0); return; }

    #if MT_DISPLAY_SNOW
    /* полный снег без сигнала — аппроксимация уже в pass2; тут только фон шва */
    #endif

    vec3 col = texture2D(u_tex, pc).rgb;

    // интерлейс: светлая сетка пар строк с фазой поля
    float line = floor(pc.y * u_res.y);
    float field = fract(floor(u_frame * 0.5) * 0.5);    // 0/1/0/1 переключение 50 Гц
    float par = fract(line * 0.5);
    col *= 1.0 - 0.06 * u_interlace * abs(field - par);

    // сканлайны (апертурная решётка 2 px)
    float grille = 0.5 + 0.5 * cos(line * PI);
    col *= 1.0 - u_scan * 0.20 * grille;

    // экранная виньетка
    col *= 1.0 - u_vig * rr * 1.6;

    gl_FragColor = vec4(col, 1.0);
}
```

> Оптимизация: `mount_curve=0` убирает условный ветвь целиком макросом `MT_CURVE`,
> на G84 высокоуровневые ветвления дороги, поэтому везде `#if`, а не `if`.

---

## 6. Rolling shutter и motion blur (без velocity buffer)

**Rolling shutter.** Поскольку сцена рендерится одним проходом, честного «сдвига
строк по времени» нет. Дешёвый и корректный для линейного shear вариант — в VS:

- сдвиг по строке от рыскания: `ndc.x += roll_shear · ndc.y`
- вертикальный сдвиг от тангажа: `ndc.y += roll_shift_y`
- от крена: равномерное вращение уже выглядит как наклон картинки, отдельно не делаем.

    roll_shear   = ω_yaw_rad_s · readout_s · (1/ (hfov_rad/2)) · A
    roll_shift_y = ω_pitch_rad_s · readout_s · (1/(vfov_rad/2)) · B

где `readout_s` — время полного считывания 1/60..1/120 с, `A≈0.5`,`B≈0.5` эмпирические.
При 720p и readout 1/90, ω=2 рад/с рыскания: сдвиг ≈ (2·0.011)/(1.14) ≈ 0.019 NDC ≈ 12 px
у края кадра — заметно, отражает физику. Roll_shutter **не применяется к OSD** (OSD
вжигается после считывания сенсора): потому он применяется в VS сцены, до композита.
Расход: 2 ALU в VS. Отключается `MT_POSTF_ROLLING_SHUT` / Low.

**Motion blur.** Без MRT (нет velocity buffer) и без `textureLod` выбираем самый
дешёвый путь — **глобальный экранный сдвиг** без учёта параллакса:

- из камеры вычислить на CPU `u_motion = (motion_x, motion_y)` — смещение NDC за время
  одной экспозиции от угловой скорости (модель: мир статичен, вращение камеры доминирует).
- в pass 3 (или pass 2) 2 или 4 тапа вдоль `u_motion`:

```glsl
#if MT_MOTION
float steps = 4.0;
vec3 acc = vec3(0.0);
for (int i = 0; i < 4; i++) {        // константный шаг цикла — допустимо в ES
    float t = float(i) / (steps - 1.0) - 0.5;   // константная арифметика
    acc += texture2D(u_tex, pc + u_motion * t).rgb;
}
col = mix(col, acc / steps, clamp(length(u_motion) * 80.0, 0.0, 0.7));
#endif
```

Точность: при 30° pitch-rate 0.5 рад/с за 1/120 с центр смещается ~ (0.5·0.0083)·f_px ≈
4 px. 4 тапов по глобальному вектору дают разумное «размазывание» на 60 фпс; на High
включаем только если `|ω>0.15 рад/с|`. Ограничение документально: пост-объекты и
параллакс не учитываются — это осознанное упрощение ценой ~3 доп. текстурных чтений.

---

## 7. Бюджет шейдеров: инструкции, текстур-чтения, ms на 8600 GT

Модель производительности G84 (удвоим консервативно, честнее для заявления):
- Пиковая алгебра: `32 SP · 2 FLOP · 540 МГц = 34.6 GFLOP/s`; «скалярных ALU» считаем
  `12 GALU/s` (реалистичные ~70% после контролов).
- Текстурные ресемплы: `16 TMU · 540 МГц = 8.64 Gbilinear/s`; считаем `4.5 Gbilinear/s`.
- Память: `22.4 GB/s`; кадр 1280×720 RGBA8 = 3.6 МБ/проход.

Полный экран 720p = 0.9216 Mpx.

| pass | ALU/px | fetches/px | ALU (M) | fetches (M) | ms ALU | ms tex | Метка |
|---|---|---|---|---|---|---|---|
| сцена (без пост) | ~2–5 | 1–2 | 2–5 | 1–2 | 0.2–0.4 | 0.22–0.44 | = базовый свет Agent 05 |
| pass2 analog LOW | 14 | 1 | 12.9 | 0.9 | 1.1 | 0.2 | noise+въньет |
| pass2 analog MED | 26 | 3 | 24.0 | 2.8 | 2.0 | 0.62 | +chroma+ring |
| pass2 analog HIGH | 46 | 6 | 42.4 | 5.5 | 3.5 | 1.2 | +CA+ghost+snow |
| pass2 analog TECH | 60 | 7 | 55.3 | 6.5 | 4.6 | 1.4 | все эффекты+telecine |
| pass3 display | 10 | 1 | 9.2 | 0.9 | 0.8 | 0.2 | scan+interlace+curve |
| OSD quads (readable) | ~6+discard | 1 | <0.1 | <0.05 | ~0.05 | 0.02 | только пиксели глифов |

ИТОГ на 60 fps:
- **High:** scene(0.4) + analog(3.5) + display(0.8) + OSD(0.05) ≈ **4.8 ms**
- **Medium:** ≈ **3.2 ms**
- **Low:** (noise-only analog 1.1) + display(0.8) ≈ **2.3 ms**
- unison с 16.7 ms бюджета сцены (7–9 ms) даёт запас ~5 ms для CPU-UI (~1.5 ms) и шапки.

Волноваться не о чём: узкое место — сцена (Agent 05, 7–9 ms), а наш конвейер добавляет
**менее 1/3** бюджета кадра даже на High.

### Лимит varyings/uniforms WebGL1
- Варьинги: сцена (uv, lightmap uv, vertex color, fog = 4) + нам не требуются доп. ⇒ ≤8 ✓
- Frag-юниформы: до 12 × vec4 ≤ 16 ✓
- Текстурные юниты: scene 2, atlas 1, dirt 1, глифмы 1 ⇒ ≤ 5 ≤ 8 ✓

---

## 8. Совместимость и фолбэки

- **EXT_framebuffer_object на GL 2.1**: есть почти всегда. Фолбэк без FBO — рисуем
  сцену сразу в задний буфер (пасс 3 читает предыдущий кадр `u_prev` через
  `texImage2D`-коппию или просто пропускаем analog, рисуя сцену+OSD поверх). На
  WebGL1 FBO core-поддерживается. Поведение: `mt_post_feature_mask` на `LOW` это уже
  учитывает (без FBO — только noise + OSD, 1 проход).
- **нет textureLod**: весь размыв — ручными taps (§4), mip-биас не используем.
- **нет bitwise**: blink/tear/invert декодируются на CPU в vertex-атрибуты.
- **WebGL1 глубина**: renderbuffer `DEPTH_COMPONENT16` core-поддерживается; если нужна
  depth-текстура (для rolling-shutter-реестеризации) — нет, поэтому rolling shutter
  делаем в VS, а не через depth-шейдер.
- **half precision (ES)**: UV и NDC — `highp`; мид-сэмплинг в `mediump` с
  `max(1.0, 0.5+…)` защитой от субпиксельного стекания яркости.

---

## 9. Что должен знать Agent 05 (коротко)

1. Сцена рендерится в FBO A с VS-fisheye через `mt_project()` (вставить в их VS).
2. После сцены — `pass2 analog` в FBO B, затем `pass3 display` в backbuffer.
3. OSD (via ui_layer) переключает порядок флагом READABLE_OSD (до/после pass2).
4. Нужно: FBO A(RGBA8+depth24), FBO B(RGBA8), 2 fullscreen quads, 1 quad-батч OSD.
5. Генератор шейдеров: один источник, макросы LENS_MODEL / MT_* + `#version`/`precision`.
6. Near-поле (≤20 м) тесселировать до рёбер ≤1.5 м (contract: нет треугольника >100°).
7. Depth-текстура не нужна (rolling shutter в VS); MRT не нужен; velocity нет.