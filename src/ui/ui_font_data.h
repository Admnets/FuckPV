/* ui_font_data.h — compact runtime metrics for the 9 IBM Plex Sans R8 strikes. */
#ifndef UI_FONT_DATA_H
#define UI_FONT_DATA_H

#include <stdint.h>

#define UI_FONT_STRIKE_COUNT 9

typedef struct {
    const char *name;
    int32_t size_px;
    int32_t line_height;
    float ascent_px;
    float descent_px;
    float baseline_y;
    int32_t origin_x;
    int32_t origin_y;
    int32_t cell_w;
    int32_t cell_h;
    int32_t cols;
    int32_t rows;
    int32_t atlas_w;
    int32_t atlas_h;
    int32_t letter_spacing_px;
    const uint8_t *advance;
    const uint8_t *col;
    const uint8_t *row;
} ui_font_strike_data;

extern const uint16_t ui_font_charset_count;
extern const uint32_t ui_font_charset[];
extern const ui_font_strike_data ui_font_strikes[UI_FONT_STRIKE_COUNT];

#endif
