#include <errno.h>
#include <limits.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <jpeglib.h>
#include "app.h"
#include "capture.h"
#include "volkeys.h"
#include "protocol.h"
#include "src/core/lv_global.h"
#include "src/image/lv_image_decoder_private.h"
#include "src/draw/lv_draw_buf_private.h"
#include "src/misc/cache/class/lv_cache_lru_rb.h"
#include "src/misc/cache/lv_cache_entry.h"

static int output = -1;
static bool failed;

static void capture_error(void)
{
    failed = true;
}

bool capture_failed(void)
{
    return failed;
}

static FILE *trace, *reference;
static uint8_t *packet;
static size_t sent, complete, used, capacity;
static int32_t (*dispatch_sw)(lv_draw_unit_t *, lv_layer_t *);

static void append(const void *src, size_t n)
{
    if (failed) return;
    if (used + n > capacity && sent) {
        memmove(packet, packet + sent, used - sent);
        used -= sent;
        complete -= sent;
        sent = 0;
    }
    if (used + n > capacity) {
        size_t size = (used + n) * 2;
        uint8_t *next = realloc(packet, size);
        if (!next) return capture_error();
        packet = next;
        capacity = size;
    }
    memcpy(packet + used, src, n);
    used += n;
}

static void byte(uint8_t value) { FIELD(value); }
static void word(uint32_t value) { FIELD(value); }

/* Surface 0 is the screen. Transient layers and reusable snapshots have even
 * IDs. Snapshots outlive their lv_layer_t, so use the backing buffer as key. */
struct surface {
    const void *key, *allocation;
    uint32_t id;
    struct surface *next;
};
static struct surface *surfaces;

static uint32_t available_id(void)
{
    uint32_t id = 2;
    for (;;) {
        struct surface *s = surfaces;
        while (s && s->id != id) s = s->next;
        if (!s) return id;
        id += 2;
    }
}

static struct surface *find(const void *key)
{
    for (struct surface *s = surfaces; s; s = s->next)
        if (s->key == key) return s;
    return NULL;
}

static void release(const void *key)
{
    for (struct surface **p = &surfaces; *p; p = &(*p)->next) {
        struct surface *s = *p;
        if (s->allocation == key) {
            byte(RELEASE);
            word(s->id);
            *p = s->next;
            free(s);
            return;
        }
    }
}

static void surface(uint32_t id, lv_area_t area, lv_color_format_t format)
{
    byte(SURFACE);
    word(id);
    FIELD(area);
    byte(format);
}

static void layer_event(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_param(e);
    if (lv_event_get_code(e) == LV_EVENT_CHILD_CREATED) {
        const void *key = l->parent ? (void *)l : (void *)l->draw_buf;
        struct surface *s = find(key);
        if (s) {
            byte(RELEASE);
            word(s->id);
        } else {
            s = malloc(sizeof *s);
            if (!s) return capture_error();
            const void *allocation = l->parent ? (void *)l : l->draw_buf->unaligned_data;
            *s = (struct surface){key, allocation, available_id(), surfaces};
            surfaces = s;
        }
        surface(s->id, l->buf_area, l->color_format);
    } else if (lv_event_get_code(e) == LV_EVENT_CHILD_DELETED && l->parent) {
        release(l);
    }
}

/* Immutable LVGL images live until their backing allocation is freed.
 * Glyph masks may use temporary storage, so cache those by content. */
struct asset {
    lv_cache_slot_size_t slot;
    uintptr_t owner;
    uint32_t id, w, h, stride;
    lv_color_format_t format;
    const uint8_t *data;
};
static lv_cache_t *assets;
static lv_draw_buf_free_cb_t free_pixels;
static lv_ll_t recycled;
static uint32_t next_asset = 3; /* ID 1 is the replaceable camera image. */
static const uint32_t *camera_pixels;
static bool camera_dirty, sent_camera;

void capture_camera(const uint32_t *pixels)
{
    camera_pixels = pixels;
    camera_dirty = pixels != NULL;
    if (!pixels && sent_camera) {
        byte(RELEASE);
        word(1);
        sent_camera = false;
    }
}

struct jpeg_failure { struct jpeg_error_mgr base; jmp_buf jump; };

static void jpeg_error(j_common_ptr common)
{
    struct jpeg_failure *error = (struct jpeg_failure *)common->err;
    longjmp(error->jump, 1);
}

static void camera_jpeg(const lv_image_dsc_t *src)
{
    if (!camera_dirty) return;
    struct jpeg_compress_struct jpeg = {0};
    struct jpeg_failure error;
    unsigned char *data = NULL;
    unsigned long size = 0;
    jpeg.err = jpeg_std_error(&error.base);
    error.base.error_exit = jpeg_error;
    if (setjmp(error.jump)) {
        jpeg_destroy_compress(&jpeg);
        free(data);
        return capture_error();
    }
    jpeg_create_compress(&jpeg);
    jpeg_mem_dest(&jpeg, &data, &size);
    jpeg.image_width = src->header.w;
    jpeg.image_height = src->header.h;
    jpeg.input_components = 4;
    jpeg.in_color_space = JCS_EXT_BGRX;
    jpeg_set_defaults(&jpeg);
    jpeg_set_quality(&jpeg, 80, TRUE);
    jpeg_start_compress(&jpeg, TRUE);
    while (jpeg.next_scanline < jpeg.image_height) {
        JSAMPROW row = (JSAMPROW)src->data + jpeg.next_scanline * src->header.stride;
        jpeg_write_scanlines(&jpeg, &row, 1);
    }
    jpeg_finish_compress(&jpeg);
    jpeg_destroy_compress(&jpeg);
    byte(CAMERA);
    word(size);
    append(data, size);
    free(data);
    sent_camera = true;
    camera_dirty = false;
}

static int32_t compare_asset(const void *left, const void *right)
{
    const struct asset *a = left, *b = right;
    if (a->owner != b->owner) return a->owner < b->owner ? -1 : 1;
    if (a->owner) return 0;
    if (a->w != b->w) return (int32_t)a->w - (int32_t)b->w;
    if (a->h != b->h) return (int32_t)a->h - (int32_t)b->h;
    if (a->stride != b->stride) return (int32_t)a->stride - (int32_t)b->stride;
    if (a->format != b->format) return (int32_t)a->format - (int32_t)b->format;
    return memcmp(a->data, b->data, (size_t)a->stride * a->h);
}

static void evict_asset(void *node, void *ctx)
{
    struct asset *a = node;
    if (!a->id) return; /* Allocation failed before the cache took ownership. */
    byte(RELEASE);
    word(a->id);
    if (!failed) {
        uint32_t *id = lv_ll_ins_head(&recycled);
        if (id) *id = a->id;
    }
    if (!a->owner) free((void *)a->data);
}

static void buffer_free(void *data)
{
    release(data);
    lv_cache_drop(assets, &(struct asset){.owner = (uintptr_t)data}, NULL);
    free_pixels(data);
}

static bool upload_asset(void *node, void *ctx)
{
    struct asset *a = node;
    size_t size = (size_t)a->stride * a->h;
    if (!a->owner) {
        uint8_t *copy = malloc(size);
        if (!copy) return false;
        a->data = memcpy(copy, a->data, size);
    }
    uint32_t *id = lv_ll_get_head(&recycled);
    if (id) {
        a->id = *id;
        lv_ll_remove(&recycled, id);
        lv_free(id);
    } else {
        a->id = next_asset;
        next_asset += 2;
    }
    byte(BITMAP);
    word(a->id);
    word(a->w);
    word(a->h);
    word(a->stride);
    byte(a->format);
    append(a->data, size);
    return true;
}

static uint32_t bitmap(uint32_t w, uint32_t h, uint32_t stride, lv_color_format_t format,
                       const uint8_t *data, const void *allocation)
{
    struct asset key = {.slot.size = sizeof key + (size_t)stride * h, .owner = (uintptr_t)allocation,
                        .w = w, .h = h, .stride = stride, .format = format, .data = data};
    lv_cache_entry_t *entry = lv_cache_acquire_or_create(assets, &key, NULL);
    if (!entry) { capture_error(); return 0; }
    uint32_t id = ((struct asset *)lv_cache_entry_get_data(entry))->id;
    lv_cache_release(assets, entry, NULL);
    return id;
}

static void begin(lv_draw_task_t *t, uint8_t type, const lv_area_t *area)
{
    lv_layer_t *l = t->target_layer;
    struct surface *s = find(l->parent ? (void *)l : (void *)l->draw_buf);
    byte(type);
    word(s ? s->id : 0);
    FIELD(t->clip_area);
    FIELD(*area);
    byte(t->opa);
}

/* These calls are scoped to lv_draw_sw_letter.c. LVGL has already
 * resolved fallback fonts, line breaks, text selection and glyph positions. */
void capture_glyph(lv_draw_task_t *t, const lv_draw_sw_blend_dsc_t *d)
{
    if (dispatch_sw) {
        uint32_t id = bitmap(lv_area_get_width(d->blend_area), lv_area_get_height(d->blend_area),
                             d->mask_stride, LV_COLOR_FORMAT_A8, d->mask_buf, NULL);
        begin(t, GLYPH, d->blend_area);
        word(id);
        FIELD(d->color);
        byte(d->opa);
    }
    lv_draw_sw_blend(t, d);
}

void capture_text_fill(lv_draw_task_t *t, lv_draw_fill_dsc_t *d, const lv_area_t *area)
{
    if (dispatch_sw) {
        begin(t, LV_DRAW_TASK_TYPE_FILL, area);
        fill_fields(d);
    }
    lv_draw_sw_fill(t, d, area);
}

void capture_text_border(lv_draw_task_t *t, const lv_draw_border_dsc_t *d, const lv_area_t *area)
{
    if (dispatch_sw) {
        begin(t, LV_DRAW_TASK_TYPE_BORDER, area);
        lv_draw_border_dsc_t border = *d;
        border_fields(&border);
    }
    lv_draw_sw_border(t, d, area);
}

static void line(lv_draw_task_t *t, const lv_draw_line_dsc_t *d)
{
    begin(t, t->type, &t->area);
    lv_draw_line_dsc_t segment = *d;
    line_fields(&segment);
}

static void image(lv_draw_task_t *t, lv_draw_image_dsc_t *d, const lv_area_t *area)
{
    const lv_image_dsc_t *src = d->src;
    if (t->type == LV_DRAW_TASK_TYPE_LAYER && !((lv_layer_t *)d->src)->draw_buf) return;
    struct surface *s = find(src);
    uint32_t id;
    if (s) id = s->id;
    else if (t->type == LV_DRAW_TASK_TYPE_LAYER) return capture_error();
    else if (lv_image_src_get_type(src) == LV_IMAGE_SRC_FILE) {
        lv_image_decoder_dsc_t decoder;
        if (lv_image_decoder_open(&decoder, src, NULL) != LV_RESULT_OK) return;
        const lv_draw_buf_t *buf = decoder.decoded;
        id = buf ? bitmap(buf->header.w, buf->header.h, buf->header.stride, buf->header.cf, buf->data, NULL) : 0;
        lv_image_decoder_close(&decoder);
        if (!id) return capture_error();
    } else {
        if (lv_image_src_get_type(src) != LV_IMAGE_SRC_VARIABLE ||
            (src->header.cf != LV_COLOR_FORMAT_A8 && src->header.cf != LV_COLOR_FORMAT_ARGB8888 &&
             src->header.cf != LV_COLOR_FORMAT_XRGB8888)) {
            return capture_error();
        }
        if (src->data == (const void *)camera_pixels) {
            camera_jpeg(src);
            id = 1;
        } else {
            const lv_draw_buf_t *buf = (const lv_draw_buf_t *)src;
            bool owned = t->type == LV_DRAW_TASK_TYPE_IMAGE && (src->header.flags & LV_IMAGE_FLAGS_ALLOCATED) &&
                         buf->handlers == lv_draw_buf_get_handlers();
            id = bitmap(src->header.w, src->header.h, src->header.stride, src->header.cf, src->data,
                        owned ? buf->unaligned_data : NULL);
        }
    }
    if (d->bitmap_mask_src || d->colorkey || d->skew_x || d->skew_y) return capture_error();
    begin(t, LV_DRAW_TASK_TYPE_IMAGE, area);
    word(id);
    image_fields(d);
}

void capture_text_image(lv_draw_task_t *t, const lv_draw_image_dsc_t *d, const lv_area_t *area)
{
    if (dispatch_sw) {
        lv_draw_image_dsc_t img = *d;
        image(t, &img, area);
    }
    lv_draw_sw_image(t, d, area);
}

static void record_task(lv_draw_task_t *t)
{
    switch (t->type) {
    case LV_DRAW_TASK_TYPE_LETTER:
    case LV_DRAW_TASK_TYPE_LABEL: return;
    case LV_DRAW_TASK_TYPE_LINE: lv_draw_line_iterate(t, t->draw_dsc, line); return;
    case LV_DRAW_TASK_TYPE_IMAGE:
    case LV_DRAW_TASK_TYPE_LAYER: image(t, t->draw_dsc, &t->area); return;
    default: break;
    }
    begin(t, t->type, &t->area);
    switch (t->type) {
    case LV_DRAW_TASK_TYPE_FILL: fill_fields(t->draw_dsc); break;
    case LV_DRAW_TASK_TYPE_BORDER: border_fields(t->draw_dsc); break;
    case LV_DRAW_TASK_TYPE_BOX_SHADOW: shadow_fields(t->draw_dsc); break;
    case LV_DRAW_TASK_TYPE_ARC:
        if (((lv_draw_arc_dsc_t *)t->draw_dsc)->img_src) return capture_error();
        arc_fields(t->draw_dsc);
        break;
    case LV_DRAW_TASK_TYPE_TRIANGLE: triangle_fields(t->draw_dsc); break;
    case LV_DRAW_TASK_TYPE_MASK_RECTANGLE: mask_fields(t->draw_dsc); break;
    case LV_DRAW_TASK_TYPE_BLUR: blur_fields(t->draw_dsc); break;
    default: capture_error();
    }
}

static int32_t dispatch(lv_draw_unit_t *unit, lv_layer_t *layer)
{
    /* The synchronous SW unit takes the first available task. */
    lv_draw_task_t *t = lv_draw_get_available_task(layer, NULL, 0);
    int32_t taken = dispatch_sw(unit, layer);
    if (taken == 1) record_task(t);
    return taken;
}

/* Only completed frames can leave the queue. A partial write must preserve
 * references to earlier resources, including on a static screen. */
bool capture_flush(void)
{
    while (!failed && sent < complete) {
        ssize_t n = write(output, packet + sent, complete - sent);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return false;
        if (n <= 0) { capture_error(); break; }
        sent += n;
    }
    return true;
}

static void begin_frame(void)
{
    word(0); /* Payload size, filled in at RENDER_READY. */
    word(E5_MAGIC);
}

static void frame_ready(lv_event_t *e)
{
    byte(BACKLIGHT);
    byte(volkeys_cut_active() ? PANEL_CUT : app.panel_blank ? PANEL_OFF : PANEL_ON);
    if (failed) return;
    uint32_t size = used - complete - sizeof size;
    memcpy(packet + complete, &size, sizeof size);
    complete = used;
    if (trace) {
        lv_draw_buf_t *buf = lv_display_get_buf_active(lv_event_get_target(e));
        if (!fwrite(packet, used, 1, trace) ||
            !fwrite(buf->data, buf->header.stride * buf->header.h, 1, reference)) abort();
        sent = complete;
    } else if (!capture_flush() && complete - sent > LV_CACHE_DEF_SIZE) {
        /* A stalled client must reconnect before its history outgrows the
         * shared image budget. Dropping individual commands corrupts replay. */
        return capture_error();
    }
    if (sent == complete) sent = complete = used = 0;
    begin_frame();
}

void capture_start(lv_display_t *display)
{
    const char *dir = getenv("PREVIEW_TRACE");
    if (dir) {
        char path[PATH_MAX];
        snprintf(path, sizeof path, "%s/tasks.bin", dir);
        trace = fopen(path, "wb");
        snprintf(path, sizeof path, "%s/native.bgra", dir);
        reference = fopen(path, "wb");
        if (!trace || !reference) { perror(dir); exit(1); }
    } else {
        output = atoi(getenv("PREVIEW_REMOTE_FD"));
    }
    if (!capture_attach(display, output)) exit(1);
}

bool capture_attach(lv_display_t *display, int fd)
{
    lv_draw_unit_t *unit = LV_GLOBAL_DEFAULT()->draw_info.unit_head;
    if (lv_draw_get_unit_count() != 1 || unit->event_cb) return false;
    failed = false;
    output = fd;
    camera_dirty = camera_pixels != NULL;
    lv_ll_init(&recycled, sizeof(uint32_t));
    assets = lv_cache_create(&lv_cache_class_lru_rb_size, sizeof(struct asset), LV_CACHE_DEF_SIZE,
                             (lv_cache_ops_t){.compare_cb = compare_asset, .create_cb = upload_asset,
                                              .free_cb = evict_asset});
    if (!assets) return false;
    lv_draw_buf_handlers_t *handlers = lv_draw_buf_get_handlers();
    free_pixels = handlers->buf_free_cb;
    handlers->buf_free_cb = buffer_free;
    dispatch_sw = unit->dispatch_cb;
    unit->dispatch_cb = dispatch;
    unit->event_cb = layer_event;
    begin_frame();
    surface(0, (lv_area_t){0, 0, lv_display_get_horizontal_resolution(display) - 1,
                          lv_display_get_vertical_resolution(display) - 1}, LV_COLOR_FORMAT_XRGB8888);
    lv_display_add_event_cb(display, frame_ready, LV_EVENT_RENDER_READY, NULL);
    return true;
}

void capture_stop(lv_display_t *display)
{
    failed = true;
    lv_display_remove_event_cb_with_user_data(display, frame_ready, NULL);
    lv_draw_unit_t *unit = LV_GLOBAL_DEFAULT()->draw_info.unit_head;
    unit->dispatch_cb = dispatch_sw;
    unit->event_cb = NULL;
    dispatch_sw = NULL;
    lv_draw_buf_get_handlers()->buf_free_cb = free_pixels;
    lv_cache_destroy(assets, NULL);
    lv_ll_clear(&recycled);
    while (surfaces) {
        struct surface *next = surfaces->next;
        free(surfaces);
        surfaces = next;
    }
    next_asset = 3;
    sent_camera = false;
    free(packet);
    packet = NULL;
    sent = complete = used = capacity = 0;
    output = -1;
}
