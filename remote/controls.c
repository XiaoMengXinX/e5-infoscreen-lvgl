#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

#include "controls.h"
#include "input.h"

static const char *const keys[] = {
    [KEY_KIND_OK] = "ok", [KEY_KIND_BACK] = "back", [KEY_KIND_MENU] = "menu",
    [KEY_KIND_LEFT] = "left", [KEY_KIND_RIGHT] = "right", [KEY_KIND_UP] = "up",
    [KEY_KIND_DOWN] = "down", [KEY_KIND_CALL] = "call", [KEY_KIND_HOTSPOT] = "hotspot",
    [KEY_KIND_POWER] = "power", [KEY_KIND_VOLUP] = "volup", [KEY_KIND_VOLDOWN] = "voldown",
};
static const char digits[] = "0123456789*#";

struct key_event remote_key(const char *name, bool down)
{
    struct key_event key = {.down = down};
    if (*name && !name[1] && strchr(digits, *name)) {
        key.kind = KEY_KIND_CHAR;
        key.ch = *name;
    } else {
        for (int i = 1; i < KEY_KIND_CHAR; i++)
            if (!strcmp(keys[i], name))
                key.kind = i;
    }
    return key;
}

int remote_number(const char *text, int max)
{
    if (!text || *text < '0' || *text > '9')
        return -1;
    char *end;
    unsigned long value = strtoul(text, &end, 10);
    return !*end && value <= (unsigned long)max ? (int)value : -1;
}

static char line[sizeof "pointer 65535 65535 1 2147483647"];
static size_t length;
static bool touching;
static struct key_event held[KEY_KIND_CHAR + sizeof digits - 1];

void remote_release(void)
{
    length = 0;
    if (touching) {
        input_touch_take();
        input_pointer(0, 0, false);
    }
    touching = false;
    for (size_t i = 0; i < sizeof held / sizeof *held; i++) {
        if (!held[i].down) continue;
        held[i].down = false;
        shell_key(&held[i]);
    }
}

static void remote_event(char *line, int width, int height)
{
    char *command = strsep(&line, " ");
    char *arg = strsep(&line, " ");
    bool pointer = !strcmp(command, "pointer");
    char *y_arg = pointer ? strsep(&line, " ") : NULL;
    char *state = strsep(&line, " ");
    if (!state || (strcmp(state, "0") && strcmp(state, "1")))
        return;
    bool down = *state == '1';
    if (pointer) {
        int x = remote_number(arg, width - 1);
        int y = remote_number(y_arg, height - 1);
        if (x < 0 || y < 0) return;
        if (!line) {
            touching = down;
            input_pointer(x, y, down);
            return;
        }
        /* Preserve sample spacing when the socket delivers a whole flick at once. */
        static double started;
        int elapsed = remote_number(line, INT_MAX);
        if (elapsed < 0) return;
        if (!touching) started = lv_tick_get();
        touching = down;
        input_pointer_at(x, y, down, started + elapsed);
    } else if (!line && !strcmp(command, "key")) {
        struct key_event key = remote_key(arg, down);
        if (!key.kind) return;
        size_t index = key.kind;
        if (key.kind == KEY_KIND_CHAR)
            index += strchr(digits, key.ch) - digits;
        if (held[index].down == down) return;
        held[index] = key;
        shell_key(&key);
    }
}

bool remote_read(int fd, int width, int height)
{
    /* One batch per timer pass. */
    char data[1024];
    ssize_t count = recv(fd, data, sizeof data, 0);
    if (count == 0 || (count < 0 && errno == ECONNRESET))
        return false;
    if (count < 0) {
        if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
            return true;
        perror("recv");
        return false;
    }
    for (ssize_t i = 0; i < count; i++) {
        if (data[i] != '\n') {
            if (!data[i])
                length = sizeof line;
            else if (length < sizeof line)
                line[length++] = data[i];
            continue;
        }
        if (length < sizeof line) {
            if (length && line[length - 1] == '\r')
                length--;
            line[length] = 0;
            remote_event(line, width, height);
        }
        length = 0;
    }
    /* Draw the latest input in this batch on the next timer pass. */
    lv_timer_ready(lv_display_get_refr_timer(lv_display_get_default()));
    return true;
}
