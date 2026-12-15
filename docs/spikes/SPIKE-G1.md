# SPIKE-G1 — GPU / OpenGL 2.1 / FBO на целевом классе железа

**Дата:** 2026-12-15. **Статус:** выполнен частично (есть живой замер OpenGL-возможностей; замер сцены B рендера невозможен до Stage 3).

## Условия
Тестовая машина: Windows 10 Домашняя x64, CPU Intel Core i5-7500 @ 3.40 ГГц (4 ядра / 4 потока),
RAM 8 ГБ, GPU AMD Radeon RX 550 (2 ГБ), драйвер 31.0.21923.11000 (01.07.2025).
Зонд: `tools/spike_g1_gl.c` (Win32 + opengl32, без SDL/glad), собран GCC 16.2.0.

## Результат зонда
```
GL_VENDOR=ATI Technologies Inc.
GL_RENDERER=Radeon RX550/550 Series
GL_VERSION=4.6.0 Compatibility Profile Context 25.8.1.250617
GLSL=4.60
MAX_TEXTURE_SIZE=16384
MAX_TEXTURE_UNITS=8
EXT_framebuffer_object=1
ARB_vertex_array_object=1
EXT_texture_compression_s3tc=1
```

## Выводы
- Целевой класс «GPU 2012+ не слабее GT 8600» подтверждён как достижимый: RX 550 даёт
  compatibility-контекст GL 4.6, полноценный GL 2.1/GLSL 1.20, `EXT_framebuffer_object`,
  `ARB_vertex_array_object`, S3TC.
- Обязательный fallback без FBO на современном GPU не нужен; путь «без VAO» остаётся как
  страховка для старых драйверов.
- Физический стенд GeForce 8600 GT не требуется (решение B3), но бюджет C3 (60+ FPS на
  1280×720, ≤250 draw calls, ≤150k tris, 2 fullscreen-прохода) остаётся проектным гейтом.

## Что не проверено
- Время кадра сцены B на RX 550 и на GPU класса GT 8600: измеримо только после появления
  `render_retro` (Stage 3); нужен отдельный прогон `mt_bench` на слабом GPU/llvmpipe.
- Поведение драйвера NVIDIA 342.x исключено из скоупа решением B3.

## Решение
Спайк закрыт для целей Stage 0: окружение GL 2.1 пригодно, стенд RX 550 использовать как
референсный, бюджет производительности проверять в Stage 3.
