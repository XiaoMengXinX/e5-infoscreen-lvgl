#include <poll.h>
#include <signal.h>
#include <string.h>
#include <time.h>

#include "api.h"
#include "app.h"
#include "drm.h"
#ifdef E5_REMOTE
#include "device.h"
#endif
#include "font.h"
#include "input.h"
#include "stk.h"
#include "update.h"

static uint32_t tick_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static volatile sig_atomic_t dump_requested;

static void request_dump(int sig)
{
    dump_requested = 1;
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "--map-sim-channels"))
        return stk_map_channels();
    signal(SIGPIPE, SIG_IGN);
    signal(SIGUSR1, request_dump);
    lv_init();
    lv_tick_set_cb(tick_ms);
    lv_display_t *display = drm_display_create("/dev/dri/card0");
    if (!display)
        return 1;
    font_init();
    api_init();
    input_init(display);
    shell_init();
    update_init();

#ifdef E5_REMOTE
    remote_init();
#endif
    struct pollfd fds[INPUT_MAX_DEVICES + 3];
    for (;;) {
        uint32_t wait = drm_display_can_draw() ? lv_timer_handler() : LV_NO_TIMER_READY;
        int timeout = wait == LV_NO_TIMER_READY ? -1 : (int)wait;
        int flip_wait = drm_display_wait();
        if (flip_wait >= 0 && (timeout < 0 || flip_wait < timeout))
            timeout = flip_wait;
        int n = input_poll_fds(fds);
        fds[n] = (struct pollfd){.fd = api_fd(), .events = POLLIN};
        fds[n + 1] = (struct pollfd){.fd = drm_display_fd(), .events = POLLIN};
        int count = n + 2;
#ifdef E5_REMOTE
        fds[count++] = remote_poll();
#endif
        int ready = poll(fds, count, timeout);
        if (dump_requested) {
            dump_requested = 0;
            drm_display_save("/tmp/screen.png");
        }
        if (ready > 0) {
            input_dispatch(fds, n);
            if (fds[n].revents & POLLIN)
                api_dispatch();
            if (fds[n + 1].revents & POLLIN)
                drm_display_dispatch();
#ifdef E5_REMOTE
            if (fds[n + 2].revents)
                remote_dispatch(fds[n + 2].revents);
#endif
        }
    }
}
