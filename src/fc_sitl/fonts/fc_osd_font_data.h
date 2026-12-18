/* SPDX-License-Identifier: MIT */
/* fc_osd_font_data.h — T-018: встроенный OSD-шрифт MAX7456 (12x18, 2 бит/пиксель).
 * Оригинальный растровый шрифт проекта (оригинальная 5x7 матрица ASCII 0x20..0x7E,
 * масштаб 2x, + пиктограммы типовых OSD-символов). Сгенерирован
 * tools/gen_osd_font.py; сторонние шрифты/данные не используются (R-12). */
#ifndef FC_OSD_FONT_DATA_H
#define FC_OSD_FONT_DATA_H

#include <stdint.h>

#define FC_OSD_FONT_DATA_GLYPHS 256u
#define FC_OSD_FONT_DATA_GLYPH_BYTES 54u
#define FC_OSD_FONT_DATA_BYTES (FC_OSD_FONT_DATA_GLYPHS * FC_OSD_FONT_DATA_GLYPH_BYTES)

extern const uint8_t fc_osd_font_builtin[FC_OSD_FONT_DATA_BYTES];

#endif /* FC_OSD_FONT_DATA_H */
