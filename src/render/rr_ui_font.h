/* rr_ui_font.h — private UI font strike registration for render_retro (T-076).
 *
 * ui_layer emits RR_CMD_TEXT with material = font atlas texture id and metrics
 * in px. render_retro itself has no access to the UI atlas layout, so mt_app
 * registers the atlases after uploading the R8->RGBA8 textures. The pointers
 * in rr_ui_font_strike are borrowed and must outlive the renderer.
 */
#ifndef RR_UI_FONT_H
#define RR_UI_FONT_H

#include <stdint.h>

#include "mt_api/render_retro.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    mt_id_t texture;            /* material id of the uploaded font atlas      */
    int32_t atlas_w, atlas_h;   /* atlas size, px                              */
    int32_t cell_w, cell_h;     /* glyph cell size, px                         */
    int32_t origin_x, origin_y; /* pen offset inside the cell, px              */
    int32_t line_height;        /* line height, px                             */
    int32_t letter_spacing_px;  /* spacing between glyphs, px                  */
    const uint32_t *charset;    /* sorted codepoints                           */
    uint16_t charset_count;
    const uint8_t *advance; /* per-glyph advance, px                       */
    const uint8_t *col;     /* per-glyph atlas column                      */
    const uint8_t *row;     /* per-glyph atlas row                         */
} rr_ui_font_strike;

/* Register up to 16 strikes (copy). Replaces the previous table. */
int rr__ui_font_register(const rr_ui_font_strike *strikes, int count);
void rr__ui_font_reset(void);

#ifdef __cplusplus
}
#endif

#endif /* RR_UI_FONT_H */
