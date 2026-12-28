#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "protocol.h"
#include "src/libs/tjpgd/tjpgd.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include "src/misc/lv_area_private.h"

#define EXPORT(name) __attribute__((export_name(#name)))
static const uint8_t *cursor, *end;
static lv_layer_t **layers;
static size_t slots;
static uint8_t *rgba;
static bool dirty;
static uint8_t backlight;
static lv_area_t damage;

static void check(bool ok)
{
    if (!ok) __builtin_trap();
}

static void read_bytes(void *dst, size_t n)
{
    check(n <= (size_t)(end - cursor));
    memcpy(dst, cursor, n);
    cursor += n;
}

static uint8_t read_byte(void)
{
    check(cursor < end);
    return *cursor++;
}

static uint32_t word(void)
{
    uint32_t x;
    FIELD(x);
    return x;
}

static lv_layer_t *get(uint32_t id)
{
    check(id < slots && layers[id]);
    return layers[id];
}

static void create(uint32_t id, lv_area_t area, lv_color_format_t cf, uint32_t stride)
{
    if (id >= slots) {
        size_t n = (size_t)id * 2 + 2;
        check(n > id && n <= SIZE_MAX / sizeof *layers);
        layers = realloc(layers, n * sizeof *layers);
        check(layers);
        memset(layers + slots, 0, (n - slots) * sizeof *layers);
        slots = n;
    }
    check(!layers[id]);
    int64_t w = (int64_t)area.x2 - area.x1 + 1, h = (int64_t)area.y2 - area.y1 + 1;
    check(w > 0 && h > 0 && w <= UINT16_MAX && h <= UINT16_MAX);
    check(cf == LV_COLOR_FORMAT_XRGB8888 || cf == LV_COLOR_FORMAT_ARGB8888 ||
          cf == LV_COLOR_FORMAT_RGB888 || cf == LV_COLOR_FORMAT_A8);
    uint32_t row = w * lv_color_format_get_size(cf);
    if (!stride) stride = row;
    check(stride >= row && stride <= UINT16_MAX && (uint64_t)stride * h <= UINT32_MAX);
    lv_layer_t *l = layers[id] = malloc(sizeof *l);
    check(l);
    lv_layer_init(l);
    l->color_format = cf;
    l->buf_area = area;
    l->draw_buf = lv_draw_buf_create(w, h, cf, stride);
    check(l->draw_buf);
    if (!id) {
        check(cf == LV_COLOR_FORMAT_XRGB8888 && area.x1 == 0 && area.y1 == 0);
        rgba = malloc(stride * h);
        check(rgba);
        damage = area;
        dirty = true;
    }
}

struct jpeg_source {
    const uint8_t *p, *end;
    lv_draw_buf_t *buf;
};

static size_t jpeg_read(JDEC *jd, uint8_t *data, size_t size)
{
    struct jpeg_source *s = jd->device;
    size_t count = LV_MIN(size, (size_t)(s->end - s->p));
    if (data) memcpy(data, s->p, count);
    s->p += count;
    return count;
}

static int jpeg_output(JDEC *jd, void *pixels, JRECT *rect)
{
    struct jpeg_source *s = jd->device;
    const uint8_t *p = pixels;
    for (int y = rect->top; y <= rect->bottom; y++) {
        uint8_t *dst = s->buf->data + y * s->buf->header.stride + rect->left * 4;
        for (int x = rect->left; x <= rect->right; x++) {
            /* LVGL's TJpgDec emits BGR. */
            memcpy(dst, p, 3);
            dst[3] = 255;
            p += 3;
            dst += 4;
        }
    }
    return 1;
}

static void camera(void)
{
    uint32_t n = word();
    check(n <= (size_t)(end - cursor));
    struct jpeg_source src = {cursor, cursor + n, NULL};
    cursor += n;
    JDEC jd;
    uint32_t scratch[4096 / sizeof(uint32_t)];
    check(jd_prepare(&jd, jpeg_read, scratch, sizeof scratch, &src) == JDR_OK);
    check(slots >= 2);
    if (!layers[1])
        create(1, (lv_area_t){0, 0, jd.width - 1, jd.height - 1}, LV_COLOR_FORMAT_XRGB8888, 0);
    src.buf = get(1)->draw_buf;
    check(jd.width == src.buf->header.w && jd.height == src.buf->header.h);
    lv_image_cache_drop(src.buf);
    check(jd_decomp(&jd, jpeg_output, 0) == JDR_OK);
}

static void resource(uint8_t op)
{
    uint32_t id = word();
    switch (op) {
    case SURFACE: {
        lv_area_t area;
        FIELD(area);
        create(id, area, read_byte(), 0);
        lv_draw_buf_clear(layers[id]->draw_buf, NULL);
        break;
    }
    case BITMAP: {
        uint32_t w = word(), h = word(), stride = word();
        check(id && w && h && stride && (uint64_t)stride * h <= (size_t)(end - cursor));
        create(id, (lv_area_t){0, 0, w - 1, h - 1}, read_byte(), stride);
        read_bytes(layers[id]->draw_buf->data, stride * h);
        break;
    }
    case RELEASE: {
        check(id);
        lv_layer_t *l = get(id);
        lv_image_cache_drop(l->draw_buf);
        lv_draw_buf_destroy(l->draw_buf);
        free(l);
        layers[id] = NULL;
        break;
    }
    }
}

static void draw(uint8_t type)
{
    uint32_t target = word();
    lv_draw_task_t t = {.type = type, .target_layer = get(target)};
    FIELD(t.clip_area);
    /* Clip bounds include shadows and transformed images beyond the task area. */
    lv_area_t clip;
    if (!target && lv_area_intersect(&clip, &t.clip_area, &t.target_layer->buf_area)) {
        if (dirty) lv_area_join(&damage, &damage, &clip);
        else damage = clip;
        dirty = true;
    }
    FIELD(t.area);
    t.opa = read_byte();
    switch (type) {
    case LV_DRAW_TASK_TYPE_FILL: {
        lv_draw_fill_dsc_t d = {0};
        fill_fields(&d);
        lv_draw_sw_fill(&t, &d, &t.area);
        break;
    }
    case LV_DRAW_TASK_TYPE_BORDER: {
        lv_draw_border_dsc_t d = {0};
        border_fields(&d);
        lv_draw_sw_border(&t, &d, &t.area);
        break;
    }
    case LV_DRAW_TASK_TYPE_BOX_SHADOW: {
        lv_draw_box_shadow_dsc_t d = {0};
        shadow_fields(&d);
        lv_draw_sw_box_shadow(&t, &d, &t.area);
        break;
    }
    case LV_DRAW_TASK_TYPE_IMAGE: {
        lv_draw_buf_t *buf = get(word())->draw_buf;
        lv_draw_image_dsc_t d = {.src = buf, .header = buf->header};
        image_fields(&d);
        lv_draw_sw_image(&t, &d, &t.area);
        break;
    }
    case GLYPH: {
        lv_draw_buf_t *buf = get(word())->draw_buf;
        check(buf->header.cf == LV_COLOR_FORMAT_A8 && buf->header.w == lv_area_get_width(&t.area) &&
              buf->header.h == lv_area_get_height(&t.area));
        lv_draw_sw_blend_dsc_t d = {.blend_area = &t.area, .mask_area = &t.area,
            .mask_buf = buf->data, .mask_stride = buf->header.stride, .mask_res = LV_DRAW_SW_MASK_RES_CHANGED};
        FIELD(d.color);
        d.opa = read_byte();
        lv_draw_sw_blend(&t, &d);
        break;
    }
    case LV_DRAW_TASK_TYPE_LINE: {
        lv_draw_line_dsc_t d = {0};
        line_fields(&d);
        lv_draw_sw_line(&t, &d);
        break;
    }
    case LV_DRAW_TASK_TYPE_ARC: {
        lv_draw_arc_dsc_t d = {0};
        arc_fields(&d);
        lv_draw_sw_arc(&t, &d, &t.area);
        break;
    }
    case LV_DRAW_TASK_TYPE_TRIANGLE: {
        lv_draw_triangle_dsc_t d = {0};
        triangle_fields(&d);
        lv_draw_sw_triangle(&t, &d);
        break;
    }
    case LV_DRAW_TASK_TYPE_MASK_RECTANGLE: {
        lv_draw_mask_rect_dsc_t d = {0};
        mask_fields(&d);
        lv_draw_sw_mask_rect(&t, &d);
        break;
    }
    case LV_DRAW_TASK_TYPE_BLUR: {
        lv_draw_blur_dsc_t d = {0};
        blur_fields(&d);
        lv_draw_sw_blur(&t, &d, &t.area);
        break;
    }
    default: __builtin_trap();
    }
}

EXPORT(backlight) uint8_t backlight_state(void) { return backlight; }
EXPORT(pixels) uint8_t *pixels(void) { return rgba; }
EXPORT(start) void start(void) { lv_init(); }
EXPORT(width) int width(void) { return get(0)->draw_buf->header.w; }
EXPORT(height) int height(void) { return get(0)->draw_buf->header.h; }

EXPORT(apply) void apply(const uint8_t *data, uint32_t size)
{
    cursor = data;
    end = data + size;
    check(word() == E5_MAGIC);
    if (!slots) check(cursor < end && *cursor == SURFACE);
    while (cursor < end) {
        uint8_t op = read_byte();
        if (op == SURFACE || op == BITMAP || op == RELEASE) resource(op);
        else if (op == CAMERA) camera();
        else if (op == BACKLIGHT) {
            backlight = read_byte();
            check(backlight <= PANEL_CUT);
        }
        else draw(op);
    }
}

EXPORT(present) const lv_area_t *present(void)
{
    if (!dirty) return NULL;
    lv_draw_buf_t *buf = get(0)->draw_buf;
    for (int y = damage.y1; y <= damage.y2; y++) {
        size_t i = (size_t)y * buf->header.stride + damage.x1 * 4;
        for (int x = damage.x1; x <= damage.x2; x++, i += 4) {
            uint32_t v;
            memcpy(&v, buf->data + i, 4);
            v = ((v & 0xffu) << 16) | (v & 0xff00u) | ((v >> 16) & 0xffu) | 0xff000000u;
            memcpy(rgba + i, &v, 4);
        }
    }
    dirty = false;
    return &damage;
}
