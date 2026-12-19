/* app_ui_assets.c — загрузка/конвертация UI-ассетов для mt_app (T-076). */
#include "app_ui_assets.h"

#include "rr_ui_font.h"
#include "ui_font_data.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define APP_UI_PANELS_W 128
#define APP_UI_PANELS_H 32
#define APP_UI_ICONS_W 128
#define APP_UI_ICONS_H 128

static void set_err(char *err, size_t cap, const char *msg) {
    if (!err || cap == 0u)
        return;
    snprintf(err, cap, "%s", msg ? msg : "");
}

static uint8_t *read_whole(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    long sz;
    uint8_t *buf;
    size_t rd;
    if (!f)
        return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    sz = ftell(f);
    if (sz < 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    buf = (uint8_t *)malloc((size_t)sz + 1u);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    rd = fread(buf, 1u, (size_t)sz, f);
    fclose(f);
    if (rd != (size_t)sz) {
        free(buf);
        return NULL;
    }
    buf[sz] = 0u;
    if (out_len)
        *out_len = (size_t)sz;
    return buf;
}

static int manifest_has(const char *manifest, const char *needle) {
    return manifest && needle && strstr(manifest, needle) != NULL;
}

static int upload_rgba8(int w, int h, const uint8_t *rgba, mt_id_t *out_id, uint32_t *vram_bytes) {
    rr_texture_desc d;
    mt_status st;
    memset(&d, 0, sizeof(d));
    d.struct_size = (uint32_t)sizeof(d);
    d.width = w;
    d.height = h;
    d.format = (uint32_t)RR_TEX_RGBA8;
    d.flags = RR_TEX_FILTER_NEAREST | RR_TEX_WRAP_CLAMP;
    d.mip_count = 1u;
    d.row_pitch = 0u;
    d.pixels = rgba;
    d.pixels_size = (size_t)w * (size_t)h * 4u;
    st = rr_upload_texture(&d, out_id);
    if (st != MT_OK)
        return -1;
    if (vram_bytes)
        *vram_bytes += (uint32_t)d.pixels_size;
    return 0;
}

static void rgba4444_to_rgba8(const uint8_t *raw, size_t pixels, uint8_t *out) {
    size_t i;
    for (i = 0u; i < pixels; i++) {
        uint32_t v = (uint32_t)raw[i * 2u] | ((uint32_t)raw[i * 2u + 1u] << 8);
        uint32_t r = (v >> 12) & 0xFu;
        uint32_t g = (v >> 8) & 0xFu;
        uint32_t b = (v >> 4) & 0xFu;
        uint32_t a = v & 0xFu;
        out[i * 4u + 0u] = (uint8_t)(r * 17u);
        out[i * 4u + 1u] = (uint8_t)(g * 17u);
        out[i * 4u + 2u] = (uint8_t)(b * 17u);
        out[i * 4u + 3u] = (uint8_t)(a * 17u);
    }
}

void app_ui_assets_init(app_ui_assets *a) {
    if (!a)
        return;
    memset(a, 0, sizeof(*a));
    (void)ui_theme_defaults(&a->theme);
}

int app_ui_assets_load(app_ui_assets *a, const char *dir, int gl_ready, char *err, size_t err_cap) {
    char path[2048];
    char needle[128];
    uint8_t *manifest = NULL;
    size_t manifest_len = 0u;
    uint8_t *raw = NULL;
    uint8_t *rgba = NULL;
    int i;
    rr_ui_font_strike strikes[APP_UI_STRIKE_COUNT];

    if (!a || !dir || !dir[0]) {
        set_err(err, err_cap, "ui assets: bad args");
        return -1;
    }
    app_ui_assets_init(a);

    snprintf(path, sizeof(path), "%s/manifest.json", dir);
    manifest = read_whole(path, &manifest_len);
    if (!manifest) {
        set_err(err, err_cap, "ui assets: cannot read manifest.json");
        return -1;
    }
    a->manifest_ok = manifest_has((const char *)manifest, "\"format_version\"") &&
                     manifest_has((const char *)manifest, "\"ui_font_xs.r8\"") &&
                     manifest_has((const char *)manifest, "\"ui_panels.rgba\"") &&
                     manifest_has((const char *)manifest, "\"ui_icons.rgba\"");
    for (i = 0; i < APP_UI_STRIKE_COUNT && a->manifest_ok; i++) {
        snprintf(needle, sizeof(needle), "\"%s.r8\"", ui_font_strikes[i].name);
        if (!manifest_has((const char *)manifest, needle))
            a->manifest_ok = 0;
    }
    free(manifest);
    manifest = NULL;
    if (!a->manifest_ok) {
        set_err(err, err_cap, "ui assets: manifest.json does not list required files");
        return -1;
    }

    memset(strikes, 0, sizeof(strikes));
    for (i = 0; i < APP_UI_STRIKE_COUNT; i++) {
        const ui_font_strike_data *s = &ui_font_strikes[i];
        size_t expect = (size_t)s->atlas_w * (size_t)s->atlas_h;
        uint32_t p;
        snprintf(path, sizeof(path), "%s/%s.r8", dir, s->name);
        raw = read_whole(path, &manifest_len);
        if (!raw || manifest_len != expect) {
            free(raw);
            set_err(err, err_cap, "ui assets: missing or bad R8 strike");
            return -1;
        }
        if (gl_ready) {
            size_t px = (size_t)s->atlas_w * (size_t)s->atlas_h;
            rgba = (uint8_t *)malloc(px * 4u);
            if (!rgba) {
                free(raw);
                set_err(err, err_cap, "ui assets: out of memory");
                return -1;
            }
            for (p = 0u; p < (uint32_t)px; p++) {
                rgba[p * 4u + 0u] = 255u;
                rgba[p * 4u + 1u] = 255u;
                rgba[p * 4u + 2u] = 255u;
                rgba[p * 4u + 3u] = raw[p];
            }
            if (upload_rgba8(s->atlas_w, s->atlas_h, rgba, &a->tex_strike[i], &a->vram_bytes) !=
                0) {
                free(rgba);
                free(raw);
                set_err(err, err_cap, "ui assets: rr_upload_texture failed (strike)");
                return -1;
            }
            free(rgba);
            rgba = NULL;
        }
        free(raw);
        raw = NULL;
        strikes[i].texture = a->tex_strike[i];
        strikes[i].atlas_w = s->atlas_w;
        strikes[i].atlas_h = s->atlas_h;
        strikes[i].cell_w = s->cell_w;
        strikes[i].cell_h = s->cell_h;
        strikes[i].origin_x = s->origin_x;
        strikes[i].origin_y = s->origin_y;
        strikes[i].line_height = s->line_height;
        strikes[i].letter_spacing_px = s->letter_spacing_px;
        strikes[i].charset = ui_font_charset;
        strikes[i].charset_count = ui_font_charset_count;
        strikes[i].advance = s->advance;
        strikes[i].col = s->col;
        strikes[i].row = s->row;
    }

    /* panels: RGBA4444 128x32 (4 cells 32x32) */
    snprintf(path, sizeof(path), "%s/ui_panels.rgba", dir);
    raw = read_whole(path, &manifest_len);
    if (!raw || manifest_len != (size_t)APP_UI_PANELS_W * APP_UI_PANELS_H * 2u) {
        free(raw);
        set_err(err, err_cap, "ui assets: missing or bad ui_panels.rgba");
        return -1;
    }
    if (gl_ready) {
        rgba = (uint8_t *)malloc((size_t)APP_UI_PANELS_W * APP_UI_PANELS_H * 4u);
        if (!rgba) {
            free(raw);
            set_err(err, err_cap, "ui assets: out of memory");
            return -1;
        }
        rgba4444_to_rgba8(raw, (size_t)APP_UI_PANELS_W * APP_UI_PANELS_H, rgba);
        if (upload_rgba8(APP_UI_PANELS_W, APP_UI_PANELS_H, rgba, &a->tex_panels, &a->vram_bytes) !=
            0) {
            free(rgba);
            free(raw);
            set_err(err, err_cap, "ui assets: rr_upload_texture failed (panels)");
            return -1;
        }
        free(rgba);
        rgba = NULL;
    }
    free(raw);
    raw = NULL;

    /* icons: RGBA4444 128x128 (8x8 cells 16x16) */
    snprintf(path, sizeof(path), "%s/ui_icons.rgba", dir);
    raw = read_whole(path, &manifest_len);
    if (!raw || manifest_len != (size_t)APP_UI_ICONS_W * APP_UI_ICONS_H * 2u) {
        free(raw);
        set_err(err, err_cap, "ui assets: missing or bad ui_icons.rgba");
        return -1;
    }
    if (gl_ready) {
        rgba = (uint8_t *)malloc((size_t)APP_UI_ICONS_W * APP_UI_ICONS_H * 4u);
        if (!rgba) {
            free(raw);
            set_err(err, err_cap, "ui assets: out of memory");
            return -1;
        }
        rgba4444_to_rgba8(raw, (size_t)APP_UI_ICONS_W * APP_UI_ICONS_H, rgba);
        if (upload_rgba8(APP_UI_ICONS_W, APP_UI_ICONS_H, rgba, &a->tex_icons, &a->vram_bytes) !=
            0) {
            free(rgba);
            free(raw);
            set_err(err, err_cap, "ui assets: rr_upload_texture failed (icons)");
            return -1;
        }
        free(rgba);
        rgba = NULL;
    }
    free(raw);
    raw = NULL;

    a->files_ok = 1;
    if (gl_ready) {
        if (rr__ui_font_register(strikes, APP_UI_STRIKE_COUNT) != 0) {
            set_err(err, err_cap, "ui assets: rr__ui_font_register failed");
            return -1;
        }
        a->gl_uploaded = 1;
    }
    return 0;
}

void app_ui_assets_apply_theme(app_ui_assets *a, ui_ctx *ctx) {
    if (!a || !ctx)
        return;
    (void)ui_theme_defaults(&a->theme);
    if (!a->gl_uploaded)
        return;
    a->theme.panel_texture = a->tex_panels;
    a->theme.icon_texture = a->tex_icons;
    a->theme.font_texture = a->tex_strike[2];
    a->theme.panel_inset_px = 8.0f;
    a->theme.font_size_px = 16;
    a->theme.line_height_px = 22;
    a->theme.icon_size_px = 16;
    a->theme.small_font_px = 12;
    a->theme.font_atlas_xs = a->tex_strike[0];
    a->theme.font_atlas_small = a->tex_strike[1];
    a->theme.font_atlas_body = a->tex_strike[2];
    a->theme.font_atlas_small_lg = a->tex_strike[3];
    a->theme.font_atlas_lg = a->tex_strike[4];
    a->theme.font_atlas_2x = a->tex_strike[5];
    a->theme.font_atlas_small_2x = a->tex_strike[6];
    a->theme.font_atlas_3x = a->tex_strike[7];
    a->theme.font_atlas_small_3x = a->tex_strike[8];
    (void)ui_theme_set(ctx, &a->theme);
}

void app_ui_assets_release(app_ui_assets *a) {
    if (!a)
        return;
    memset(a, 0, sizeof(*a));
}
