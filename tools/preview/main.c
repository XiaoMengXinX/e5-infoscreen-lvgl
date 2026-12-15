#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "api.h"
#include "app.h"
#include "drm.h"
#include "font.h"
#include "input.h"

#ifdef __APPLE__
int run_window(int width, int height, const char *output);
#else
int __real_clock_gettime(clockid_t clock, struct timespec *time);

int __wrap_clock_gettime(clockid_t clock, struct timespec *time)
{
    if (clock != CLOCK_MONOTONIC)
        return __real_clock_gettime(clock, time);
    uint32_t ms = lv_tick_get();
    time->tv_sec = ms / 1000;
    time->tv_nsec = (ms % 1000) * 1000000L;
    return 0;
}
#endif

static void advance(int ms)
{
    while (ms > 0) {
        int step = LV_MIN(ms, 16);
        lv_tick_inc(step);
        lv_timer_handler();
        ms -= step;
    }
}

static void press(const char *name)
{
    static const struct {
        const char *name;
        enum key_kind kind;
    } keys[] = {
        {"ok", KEY_KIND_OK}, {"back", KEY_KIND_BACK}, {"menu", KEY_KIND_MENU},
        {"left", KEY_KIND_LEFT}, {"right", KEY_KIND_RIGHT}, {"up", KEY_KIND_UP},
        {"down", KEY_KIND_DOWN}, {"call", KEY_KIND_CALL}, {"hotspot", KEY_KIND_HOTSPOT},
    };
    struct key_event key = {.down = true};
    if (strlen(name) == 1 && strchr("0123456789*#", *name)) {
        key.kind = KEY_KIND_CHAR;
        key.ch = *name;
    }
    for (size_t index = 0; index < sizeof keys / sizeof *keys; index++)
        if (!strcmp(keys[index].name, name))
            key.kind = keys[index].kind;
    if (!key.kind) {
        fprintf(stderr, "Unknown key: %s\n", name);
        exit(1);
    }
    shell_key(&key);
    advance(80);
    key.down = false;
    shell_key(&key);
}

static void gesture(int x, int y, int end_x, int end_y, int steps)
{
    input_pointer(x, y, true);
    for (int step = 1; step <= steps; step++) {
        advance(16);
        input_pointer(x + (end_x - x) * step / steps, y + (end_y - y) * step / steps, true);
    }
    input_pointer(end_x, end_y, false);
}

static void open_page(const char *name)
{
    static const char *const pages[PAGE_COUNT] = {
        "overview", "signal", "traffic", "sms", "hotspot", "device", "details", "settings", "apps"
    };
    if (!strcmp(name, "lock"))
        return;
    lock_dismiss();
    if (!strcmp(name, "phone")) {
        phone_open();
        return;
    }
    for (int page = 0; page < PAGE_COUNT; page++)
        if (!strcmp(name, pages[page])) {
            shell_show(page);
            return;
        }
    fprintf(stderr, "Unknown page: %s\n", name);
    exit(1);
}

int main(int argc, char **argv)
{
    if (argc < 4)
        return 1;
    lv_init();
    lv_display_t *display = memory_display_create(atoi(argv[1]), atoi(argv[2]));
    if (!display)
        return 1;
    font_init();
    input_init(display);
    api_init();
    shell_init();
    advance(64);
    open_page(argv[3]);
    advance(400);
    for (int index = 4; index < argc; index++) {
        const char *action = argv[index];
        int x, y, end_x, end_y, ms;
        if (!strncmp(action, "key:", 4))
            press(action + 4);
        else if (sscanf(action, "tap:%d,%d", &x, &y) == 2)
            gesture(x, y, x, y, 4);
        else if (sscanf(action, "swipe:%d,%d,%d,%d", &x, &y, &end_x, &end_y) == 4)
            gesture(x, y, end_x, end_y, 18);
        else if (sscanf(action, "wait:%d", &ms) == 1 && ms >= 0) {
            advance(ms);
            continue;
        } else {
            fprintf(stderr, "Unknown action: %s\n", action);
            return 1;
        }
        advance(400);
    }
    lv_refr_now(display);
#ifdef __APPLE__
    if (getenv("PREVIEW_WINDOW"))
        return run_window(atoi(argv[1]), atoi(argv[2]), getenv("PREVIEW_WINDOW"));
#endif
    return !drm_display_save("screen.png");
}
