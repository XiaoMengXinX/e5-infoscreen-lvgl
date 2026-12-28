#pragma once

#include "lvgl.h"

void capture_start(lv_display_t *display);
bool capture_attach(lv_display_t *display, int fd);
void capture_stop(lv_display_t *display);
bool capture_failed(void);
/* Returns false while the socket needs POLLOUT. */
bool capture_flush(void);
void capture_camera(const uint32_t *pixels);
