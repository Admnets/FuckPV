/* SPDX-License-Identifier: MIT */
/* fc_osd_font_data.h вЂ” T-018: РІСЃС‚СЂРѕРµРЅРЅС‹Р№ OSD-С€СЂРёС„С‚ MAX7456 (12x18, 2 Р±РёС‚/РїРёРєСЃРµР»СЊ).
 * РћСЂРёРіРёРЅР°Р»СЊРЅС‹Р№ СЂР°СЃС‚СЂРѕРІС‹Р№ С€СЂРёС„С‚ РїСЂРѕРµРєС‚Р° (РѕСЂРёРіРёРЅР°Р»СЊРЅР°СЏ 5x7 РјР°С‚СЂРёС†Р° ASCII 0x20..0x7E,
 * РјР°СЃС€С‚Р°Р± 2x, + РїРёРєС‚РѕРіСЂР°РјРјС‹ С‚РёРїРѕРІС‹С… OSD-СЃРёРјРІРѕР»РѕРІ). РЎРіРµРЅРµСЂРёСЂРѕРІР°РЅ
 * tools/gen_osd_font.py; СЃС‚РѕСЂРѕРЅРЅРёРµ С€СЂРёС„С‚С‹/РґР°РЅРЅС‹Рµ РЅРµ РёСЃРїРѕР»СЊР·СѓСЋС‚СЃСЏ (R-12). */
#ifndef FC_OSD_FONT_DATA_H
#define FC_OSD_FONT_DATA_H

#include <stdint.h>

#define FC_OSD_FONT_DATA_GLYPHS 256u
#define FC_OSD_FONT_DATA_GLYPH_BYTES 54u
#define FC_OSD_FONT_DATA_BYTES (FC_OSD_FONT_DATA_GLYPHS * FC_OSD_FONT_DATA_GLYPH_BYTES)

extern const uint8_t fc_osd_font_builtin[FC_OSD_FONT_DATA_BYTES];

#endif /* FC_OSD_FONT_DATA_H */
