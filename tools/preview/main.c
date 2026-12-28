#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "api.h"
#include "app.h"
#include "drm.h"
#include "font.h"
#include "input.h"
#include "controls.h"

#ifdef __APPLE__
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>

#include "capture.h"
#include "window.h"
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
    struct key_event key = remote_key(name, true);
    if (!key.kind) {
        fprintf(stderr, "Unknown key: %s\n", name);
        exit(1);
    }
    shell_key(&key);
    advance(80);
    key.down = false;
    shell_key(&key);
}

#ifdef __APPLE__
static uint32_t tick_offset;

static uint32_t remote_tick(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return tick_offset + (uint32_t)(now.tv_sec * 1000 + now.tv_nsec / 1000000);
}

bool remote_wait(int fd, int width, int height, uint32_t wait)
{
    struct pollfd input = {.fd = fd, .events = POLLIN};
    if (!capture_flush()) input.events |= POLLOUT;
    if (capture_failed()) return false;
    int ready = poll(&input, 1, wait == LV_NO_TIMER_READY ? -1 : (int)wait);
    if (ready < 0) {
        if (errno == EINTR) return true;
        perror("poll");
        exit(1);
    }
    if (input.revents & POLLOUT) capture_flush();
    if (input.revents & (POLLIN | POLLHUP | POLLERR))
        return remote_read(fd, width, height);
    return true;
}

static void sample_animation(lv_event_t *event)
{
    /* A refresh may precede the animation timer in the same LVGL pass. */
    lv_anim_refr_now();
}
#endif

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
    int width = atoi(argv[1]), height = atoi(argv[2]);
    lv_display_t *display = memory_display_create(width, height);
    if (!display)
        return 1;
    font_init();
    input_init(display);
    api_init();
#ifdef __APPLE__
    const char *remote = getenv("PREVIEW_REMOTE_FD");
    int fd = remote_number(remote, INT_MAX);
    if (remote && fd < 0) {
        fprintf(stderr, "Invalid PREVIEW_REMOTE_FD\n");
        return 1;
    }
    if (remote || getenv("PREVIEW_TRACE")) {
        if (remote) {
            /* On macOS a large AF_UNIX send can block despite MSG_DONTWAIT. */
            int flags = fcntl(fd, F_GETFL);
            if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
                perror("preview socket");
                return 1;
            }
            signal(SIGPIPE, SIG_IGN);
        }
        const char *full = getenv("PREVIEW_FULL");
        if (!full || strcmp(full, "1"))
            lv_display_set_render_mode(display, LV_DISPLAY_RENDER_MODE_DIRECT);
        app.remote = true;
        capture_start(display);
    }
#endif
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
    if (remote) {
        /* Keep timers started by advance() on the same timeline. */
        tick_offset = lv_tick_get() - remote_tick();
        lv_tick_set_cb(remote_tick);
        lv_timer_set_period(lv_display_get_refr_timer(display), (uint32_t)drm_display_period());
        lv_display_add_event_cb(display, sample_animation, LV_EVENT_REFR_START, NULL);
    }
    if (getenv("PREVIEW_WINDOW"))
        return run_window(width, height, getenv("PREVIEW_WINDOW"), fd);
    if (remote) {
        while (remote_wait(fd, width, height, lv_timer_handler())) {}
        return 0;
    }
#endif
    return !drm_display_save("screen.png");
}
