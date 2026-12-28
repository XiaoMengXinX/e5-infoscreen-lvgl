#pragma once

#include "src/draw/sw/lv_draw_sw.h"
#include "src/draw/sw/blend/lv_draw_sw_blend_private.h"

/* LVGL 9.6, little endian. Each frame starts with E5_MAGIC, followed by
 * commands in paint order. Share the field list, never pointers or padding. */
#define E5_MAGIC 0x03355245u
enum backlight_state { PANEL_OFF, PANEL_ON, PANEL_CUT };

enum command {
    SURFACE = 0x80, RELEASE, BITMAP, GLYPH, CAMERA, BACKLIGHT
};

_Static_assert(sizeof(lv_color_t) == 3 && sizeof(lv_area_t) == 16 && sizeof(lv_point_precise_t) == 8,
               "Unexpected LVGL coordinate or color layout");

#ifdef __wasm__
static void read_bytes(void *dst, size_t n);
static uint8_t read_byte(void);
#define FIELD(x) read_bytes(&(x), sizeof(x))
#define BITS(x) ((x) = read_byte())
#else
static void capture_error(void);
static void append(const void *src, size_t n);
static void byte(uint8_t value);
#define FIELD(x) append(&(x), sizeof(x))
#define BITS(x) byte(x)
#endif

static void gradient(lv_grad_dsc_t *g)
{
    BITS(g->dir);
    if (g->dir == LV_GRAD_DIR_NONE) return;
    BITS(g->extend);
    FIELD(g->stops_count);
    if (g->stops_count > LV_GRADIENT_MAX_STOPS || g->dir > LV_GRAD_DIR_HOR) {
#ifdef __wasm__
        abort();
#else
        capture_error();
        return;
#endif
    }
    for (int i = 0; i < g->stops_count; i++) {
        FIELD(g->stops[i].color);
        FIELD(g->stops[i].opa);
        FIELD(g->stops[i].frac);
    }
}

static void fill_fields(lv_draw_fill_dsc_t *d)
{
    FIELD(d->radius);
    FIELD(d->opa);
    FIELD(d->color);
    gradient(&d->grad);
}

static void border_fields(lv_draw_border_dsc_t *d)
{
    FIELD(d->radius);
    FIELD(d->color);
    FIELD(d->width);
    FIELD(d->opa);
    BITS(d->side);
}

static void shadow_fields(lv_draw_box_shadow_dsc_t *d)
{
    FIELD(d->radius);
    FIELD(d->color);
    FIELD(d->width);
    FIELD(d->spread);
    FIELD(d->ofs_x);
    FIELD(d->ofs_y);
    FIELD(d->opa);
    BITS(d->bg_cover);
}

static void image_fields(lv_draw_image_dsc_t *d)
{
    FIELD(d->clip_radius);
    FIELD(d->rotation);
    FIELD(d->scale_x);
    FIELD(d->scale_y);
    FIELD(d->pivot);
    FIELD(d->recolor);
    FIELD(d->recolor_opa);
    FIELD(d->opa);
    BITS(d->blend_mode);
    BITS(d->antialias);
    BITS(d->tile);
    FIELD(d->image_area);
}

static void line_fields(lv_draw_line_dsc_t *d)
{
    FIELD(d->p1);
    FIELD(d->p2);
    FIELD(d->color);
    FIELD(d->width);
    FIELD(d->dash_width);
    FIELD(d->dash_gap);
    FIELD(d->opa);
    BITS(d->round_start);
    BITS(d->round_end);
    BITS(d->raw_end);
}

static void arc_fields(lv_draw_arc_dsc_t *d)
{
    FIELD(d->color);
    FIELD(d->width);
    FIELD(d->start_angle);
    FIELD(d->end_angle);
    FIELD(d->center);
    FIELD(d->radius);
    FIELD(d->opa);
    BITS(d->rounded);
}

static void triangle_fields(lv_draw_triangle_dsc_t *d)
{
    FIELD(d->p);
    FIELD(d->color);
    FIELD(d->opa);
    gradient(&d->grad);
}

static void mask_fields(lv_draw_mask_rect_dsc_t *d)
{
    FIELD(d->area);
    FIELD(d->radius);
    BITS(d->keep_outside);
}

static void blur_fields(lv_draw_blur_dsc_t *d)
{
    FIELD(d->blur_radius);
    FIELD(d->corner_radius);
    BITS(d->quality);
}
