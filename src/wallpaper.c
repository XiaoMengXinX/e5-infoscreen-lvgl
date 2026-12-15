#include "wallpaper.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef HAVE_LIBPNG
#include <png.h>
#endif

#include "src/image/lv_image_decoder_private.h"
#include "src/misc/cache/instance/lv_image_cache.h"

#include "theme.h"

static const char *const paths[] = {"A:/etc/e5-infoscreen/wallpapers/desktop.png",
                                    "A:/etc/e5-infoscreen/wallpapers/lock.png"};

/* The wash by height: strongest under the status bar and title, and on the lock
 * screen under its clock and its hint at the foot. Opacity out of 255. */
static const struct {
    float at;
    int opa;
} washes[][4] = {
    {{0, 160}, {0.14f, 160}, {0.30f, 100}, {1, 100}},
    {{0, 150}, {0.45f, 100}, {0.78f, 100}, {1, 150}},
};

static lv_draw_buf_t *bufs[2];
static bool tried[2];

static int wash(enum wallpaper which, float at)
{
    int i = 1;
    while (i < 3 && at > washes[which][i].at)
        i++;
    float a = washes[which][i - 1].at, b = washes[which][i].at;
    float t = (at - a) / (b - a);
    return (int)(washes[which][i - 1].opa + (washes[which][i].opa - washes[which][i - 1].opa) * t);
}

/* Round the Q32 step down so the last sample stays inside the source. */
struct crop {
    uint64_t x, y, step;
};

static struct crop cover(int32_t sw, int32_t sh, int32_t w, int32_t h)
{
    uint64_t width = (uint64_t)sw << 32, height = (uint64_t)sh << 32;
    uint64_t step = LV_MIN(width / w, height / h);
    return (struct crop){(width - w * step) / 2, (height - h * step) / 2, step};
}

static void composite_row(uint8_t *px, const uint8_t *row, int32_t w, const struct crop *crop,
                          bool alpha, bool rgba_order, uint32_t k)
{
    uint32_t bg0 = theme.bg.blue, bg1 = theme.bg.green, bg2 = theme.bg.red;
    uint32_t inv_k = 255u - k;
    uint32_t bg_k0 = bg0 * k + 128u, bg_k1 = bg1 * k + 128u, bg_k2 = bg2 * k + 128u;
    uint64_t sx_fp = crop->x;
    int c0 = rgba_order ? 2 : 0, c1 = 1, c2 = rgba_order ? 0 : 2;
    for (int32_t x = 0; x < w; x++, px += 4, sx_fp += crop->step) {
        const uint8_t *s = row + ((size_t)(sx_fp >> 32) << 2);
        uint32_t s0 = s[c0], s1 = s[c1], s2 = s[c2];
        if (alpha && s[3] != 255) {
            uint32_t a = s[3], inv_a = 255u - a;
            uint32_t t0 = s0 * a + bg0 * inv_a + 128u;
            uint32_t t1 = s1 * a + bg1 * inv_a + 128u;
            uint32_t t2 = s2 * a + bg2 * inv_a + 128u;
            s0 = (t0 + (t0 >> 8)) >> 8;
            s1 = (t1 + (t1 >> 8)) >> 8;
            s2 = (t2 + (t2 >> 8)) >> 8;
        }
        uint32_t o0 = s0 * inv_k + bg_k0;
        uint32_t o1 = s1 * inv_k + bg_k1;
        uint32_t o2 = s2 * inv_k + bg_k2;
        px[0] = (uint8_t)((o0 + (o0 >> 8)) >> 8);
        px[1] = (uint8_t)((o1 + (o1 >> 8)) >> 8);
        px[2] = (uint8_t)((o2 + (o2 >> 8)) >> 8);
        px[3] = 0xff;
    }
}

#ifdef HAVE_LIBPNG
static lv_draw_buf_t *load_png(enum wallpaper which, int32_t w, int32_t h)
{
    FILE *f = fopen(paths[which] + 2, "rb");
    if (!f)
        return NULL;
    uint8_t sig[8];
    if (fread(sig, 1, 8, f) != 8 || png_sig_cmp(sig, 0, 8)) {
        fclose(f);
        return NULL;
    }
    png_structp png = png_create_read_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    png_infop info = png ? png_create_info_struct(png) : NULL;
    lv_draw_buf_t *volatile out = NULL;
    uint8_t *volatile row_buf = NULL;
    volatile bool ok = false;
    if (!info)
        goto done;
    if (setjmp(png_jmpbuf(png)))
        goto done;
    png_init_io(png, f);
    png_set_sig_bytes(png, 8);
    png_read_info(png, info);
    int32_t sw = (int32_t)png_get_image_width(png, info);
    int32_t sh = (int32_t)png_get_image_height(png, info);
    int ct = png_get_color_type(png, info);
    int bd = png_get_bit_depth(png, info);
    if (bd == 16)
        png_set_strip_16(png);
    if (ct == PNG_COLOR_TYPE_PALETTE)
        png_set_palette_to_rgb(png);
    if (ct == PNG_COLOR_TYPE_GRAY && bd < 8)
        png_set_expand_gray_1_2_4_to_8(png);
    bool transparent = png_get_valid(png, info, PNG_INFO_tRNS);
    if (transparent)
        png_set_tRNS_to_alpha(png);
    if (ct == PNG_COLOR_TYPE_GRAY || ct == PNG_COLOR_TYPE_GRAY_ALPHA)
        png_set_gray_to_rgb(png);
    bool alpha = (ct & PNG_COLOR_MASK_ALPHA) || transparent;
    if (!alpha)
        png_set_filler(png, 0xff, PNG_FILLER_AFTER);
    if (png_get_interlace_type(png, info) != PNG_INTERLACE_NONE)
        goto done;
    png_read_update_info(png, info);
    out = lv_draw_buf_create(w, h, LV_COLOR_FORMAT_XRGB8888, LV_STRIDE_AUTO);
    row_buf = malloc(png_get_rowbytes(png, info));
    if (!out || !row_buf)
        goto done;
    struct crop crop = cover(sw, sh, w, h);
    int32_t cur_sy = -1;
    for (int32_t y = 0; y < h; y++) {
        int32_t sy = (int32_t)((crop.y + y * crop.step) >> 32);
        while (cur_sy < sy) {
            png_read_row(png, row_buf, NULL);
            cur_sy++;
        }
        uint8_t *px = out->data + (size_t)out->header.stride * (size_t)y;
        composite_row(px, row_buf, w, &crop, alpha, true, (uint32_t)wash(which, (float)y / h));
    }
    ok = true;
done:
    free(row_buf);
    if (png)
        png_destroy_read_struct(&png, info ? &info : NULL, NULL);
    fclose(f);
    if (!ok) {
        lv_draw_buf_destroy(out);
        return NULL;
    }
    return out;
}
#endif

static lv_draw_buf_t *load(enum wallpaper which)
{
    lv_display_t *display = lv_display_get_default();
    int32_t w = lv_display_get_horizontal_resolution(display), h = lv_display_get_vertical_resolution(display);
#ifdef HAVE_LIBPNG
    lv_draw_buf_t *fast = load_png(which, w, h);
    if (fast)
        return fast;
#endif
    lv_image_decoder_dsc_t dsc;
    if (lv_image_decoder_open(&dsc, paths[which], NULL) != LV_RESULT_OK)
        return NULL;
    const lv_draw_buf_t *src = dsc.decoded;
    lv_draw_buf_t *out = NULL;
    if (src && (src->header.cf == LV_COLOR_FORMAT_ARGB8888 || src->header.cf == LV_COLOR_FORMAT_XRGB8888))
        out = lv_draw_buf_create(w, h, LV_COLOR_FORMAT_XRGB8888, LV_STRIDE_AUTO);
    if (out) {
        struct crop crop = cover(src->header.w, src->header.h, w, h);
        bool alpha = src->header.cf == LV_COLOR_FORMAT_ARGB8888;
        for (int32_t y = 0; y < h; y++) {
            int32_t sy = (int32_t)((crop.y + y * crop.step) >> 32);
            const uint8_t *row = src->data + (size_t)src->header.stride * (size_t)sy;
            uint8_t *px = out->data + (size_t)out->header.stride * (size_t)y;
            composite_row(px, row, w, &crop, alpha, false, (uint32_t)wash(which, (float)y / h));
        }
    }
    lv_image_decoder_close(&dsc);
    lv_image_cache_drop(paths[which]);
    return out;
}

const lv_draw_buf_t *wallpaper_get(enum wallpaper which)
{
    if (!(which == WALLPAPER_DESKTOP ? theme.desktop_wallpaper : theme.lock_wallpaper))
        return NULL;
    if (!tried[which]) {
        tried[which] = true;
        bufs[which] = load(which);
    }
    return bufs[which];
}

void wallpaper_background(lv_obj_t *obj)
{
    const lv_draw_buf_t *pixels = wallpaper_get(WALLPAPER_DESKTOP);
    if (!pixels)
        return;
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_update_layout(obj);
    lv_area_t content;
    lv_obj_get_content_coords(obj, &content);
    lv_obj_t *image = lv_image_create(obj);
    lv_image_set_src(image, pixels);
    lv_obj_set_floating(image, true);
    /* Keep the wallpaper aligned to the panel across views with different padding. */
    lv_obj_set_pos(image, -content.x1, -content.y1);
    lv_obj_move_background(image);
}

void wallpaper_reset(void)
{
    for (int i = 0; i < 2; i++) {
        if (bufs[i])
            lv_draw_buf_destroy(bufs[i]);
        bufs[i] = NULL;
        tried[i] = false;
    }
}
