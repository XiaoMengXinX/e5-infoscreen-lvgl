#define _GNU_SOURCE
#include <stdio.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include "capture.h"
#include "controls.h"
#include "device.h"

static int listener = -1, client = -1;

void remote_init(void)
{
    if (!remote_install()) return;
    /* The LuCI bridge runs as root. Only a local root peer may attach. */
    struct sockaddr_un addr = {.sun_family = AF_UNIX, .sun_path = "/var/run/e5-remote.sock"};
    listener = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    unlink(addr.sun_path);
    if (listener < 0 || bind(listener, (void *)&addr, sizeof addr) || listen(listener, 1)) {
        perror("e5-remote");
        if (listener >= 0) close(listener);
        listener = -1;
    }
}

static void disconnect(void)
{
    capture_stop(lv_display_get_default());
    remote_release();
    screen_set_remote(false);
    close(client);
    client = -1;
}

struct pollfd remote_poll(void)
{
    if (client >= 0) {
        bool done = capture_flush();
        if (!capture_failed())
            return (struct pollfd){.fd = client, .events = POLLIN | (done ? 0 : POLLOUT)};
        disconnect();
    }
    return (struct pollfd){.fd = listener, .events = POLLIN};
}

void remote_dispatch(short events)
{
    lv_display_t *display = lv_display_get_default();
    if (client < 0) {
        int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
        if (fd < 0) return;
        struct ucred cred;
        socklen_t size = sizeof cred;
        if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &size) || cred.uid || !capture_attach(display, fd)) {
            close(fd);
            return;
        }
        client = fd;
        screen_set_remote(true);
    } else if (events & (POLLERR | POLLHUP | POLLNVAL) ||
               ((events & POLLIN) && !remote_read(client, lv_display_get_horizontal_resolution(display),
                                                  lv_display_get_vertical_resolution(display)))) {
        disconnect();
    }
}
